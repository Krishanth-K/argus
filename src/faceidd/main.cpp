#include <fcntl.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <systemd/sd-daemon.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

#include "config.hpp"
#include "faceid/ipc.hpp"
#include "session.hpp"

namespace {

using namespace std::chrono_literals;
using faceid::ipc::Clock;

class Fd {
public:
    explicit Fd(int fd) : fd_(fd) {}
    ~Fd() {
        if (fd_ >= 0) {
            close(fd_);
        }
    }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    Fd(Fd&&) = delete;
    Fd& operator=(Fd&&) = delete;
    int get() const { return fd_; }

private:
    int fd_;
};

class SocketPath {
public:
    explicit SocketPath(std::string path) : path_(std::move(path)) {}
    ~SocketPath() {
        if (bound_) {
            unlink(path_.c_str());
        }
    }
    SocketPath(const SocketPath&) = delete;
    SocketPath& operator=(const SocketPath&) = delete;
    SocketPath(SocketPath&&) = delete;
    SocketPath& operator=(SocketPath&&) = delete;

    void bind_socket(int fd) {
        const auto parent = std::filesystem::path(path_).parent_path();
        struct stat info{};
        if (!parent.is_absolute() || stat(parent.c_str(), &info) != 0 || !S_ISDIR(info.st_mode) ||
            info.st_uid != geteuid() || (info.st_mode & 0077U) != 0) {
            throw std::runtime_error("standalone socket must be in a private directory");
        }
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        if (path_.size() >= sizeof(address.sun_path)) {
            throw std::runtime_error("standalone socket path is too long");
        }
        std::ranges::copy(path_, std::begin(address.sun_path));
        if (bind(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) {
            throw std::runtime_error("cannot bind standalone socket");
        }
        bound_ = true;
    }

private:
    std::string path_;
    bool bound_ = false;
};

void serve(int listener, int kde_listener, faceid::RequestHandler& requests) {
    const Fd epoll(epoll_create1(EPOLL_CLOEXEC));
    epoll_event event{};
    for (const int fd : {listener, kde_listener}) {
        if (fd < 0) {
            continue;
        }
        event.events = EPOLLIN;
        event.data.fd = fd;
        const int flags = fcntl(fd, F_GETFL);
        if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0 ||
            epoll_ctl(epoll.get(), EPOLL_CTL_ADD, fd, &event) != 0) {
            throw std::runtime_error("cannot monitor daemon socket");
        }
    }
    if (sd_notify(0, "READY=1") < 0) {
        throw std::runtime_error("cannot notify systemd");
    }

    const auto owner = geteuid();
    std::atomic<bool> active{false};
    std::jthread worker;
    auto last_request = Clock::now();
    for (;;) {
        const auto events = epoll_wait(epoll.get(), &event, 1, 1000);
        if (events < 0) {
            if (errno == EINTR) {
                continue;
            }
            throw std::runtime_error("daemon socket wait failed");
        }
        if (events == 0) {
            if (!active.load() && Clock::now() - last_request >= 120s) {
                return;
            }
            continue;
        }
        const bool kde = event.data.fd == kde_listener;
        const int fd = accept4(event.data.fd, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (fd < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ||
                errno == ECONNABORTED) {
                continue;
            }
            throw std::runtime_error("daemon accept failed");
        }
        faceid::ipc::Connection client(fd);
        const auto peer = client.peer();
        if (!peer || peer->pid <= 0 || (kde ? peer->uid == 0 : peer->uid != owner)) {
            continue;
        }
        last_request = Clock::now();
        if (active.exchange(true)) {
            static_cast<void>(client.send({.verb = FACEID_VERB_ERR, .fields = {{"code", "busy"}}},
                                          Clock::now() + 50ms));
            continue;
        }
        worker = std::jthread(
            [&active, &requests, credentials = *peer, kde, socket = std::move(client)]() mutable {
                try {
                    requests.handle(socket, credentials, kde);
                } catch (...) {
                    std::fputs("faceidd: worker failed\n", stderr);
                }
                active.store(false);
            });
    }
}

int daemon(std::span<char*> args) {
    if (args.size() == 2 && std::string_view(args.front()) == "--init-key") {
        faceid::store::TemplateStore::initialize_key(args.back());
        return 0;
    }
    std::filesystem::path config = FACEID_DEFAULT_CONFIG_PATH;
    std::string standalone;
    for (std::size_t index = 0; index < args.size(); index += 2) {
        const std::string_view key(args[index]);
        if (index + 1 >= args.size()) {
            throw std::runtime_error("missing value for daemon option");
        }
        if (key == "--config") {
            config = args[index + 1];
        } else if (key == "--socket") {
            standalone = args[index + 1];
        } else {
            throw std::runtime_error("usage: faceidd [--config FILE] [--socket PATH]");
        }
    }
    std::unique_ptr<SocketPath> path;
    const int activated = sd_listen_fds(1);
    if ((standalone.empty() && activated != 1 && activated != 2) ||
        (!standalone.empty() && activated != 0)) {
        throw std::runtime_error("expected systemd sockets or an explicit standalone socket");
    }
    const Fd listener(standalone.empty()
                          ? SD_LISTEN_FDS_START
                          : socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0));
    if (listener.get() < 0) {
        throw std::runtime_error("cannot create daemon socket");
    }
    const Fd second(activated == 2 ? SD_LISTEN_FDS_START + 1 : -1);
    int admin_fd = listener.get();
    int kde_fd = second.get();
    if (standalone.empty()) {
        // Socket units are passed in unspecified order. Identify each by its bound path.
        constexpr auto kde_path = "/run/faceid/kde.sock";
        if (kde_fd >= 0 && sd_is_socket_unix(admin_fd, SOCK_STREAM, 1, kde_path, 0) == 1) {
            std::swap(admin_fd, kde_fd);
        }
        if (sd_is_socket_unix(admin_fd, SOCK_STREAM, 1, FACEID_SOCKET_PATH, 0) != 1 ||
            (kde_fd >= 0 && sd_is_socket_unix(kde_fd, SOCK_STREAM, 1, kde_path, 0) != 1)) {
            throw std::runtime_error("unexpected socket passed by systemd");
        }
    } else {
        path = std::make_unique<SocketPath>(standalone);
        path->bind_socket(listener.get());
        if (listen(listener.get(), 8) != 0) {
            throw std::runtime_error("cannot listen on standalone socket");
        }
    }
    faceid::RequestHandler requests(faceid::load_config(config));
    serve(admin_fd, kde_fd, requests);
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    umask(0077);
    try {
        const std::span args(argv, static_cast<std::size_t>(argc));
        return daemon(args.subspan(1));
    } catch (const std::exception& error) {
        std::fprintf(stderr, "faceidd: %s\n", error.what());
        return 1;
    }
}

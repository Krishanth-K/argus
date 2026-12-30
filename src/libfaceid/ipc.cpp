#include "faceid/ipc.hpp"

#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <climits>
#include <cstddef>
#include <stdexcept>
#include <utility>

namespace faceid::ipc {
namespace {

bool wait(int fd, short events, Deadline deadline) {
    while (Clock::now() < deadline) {
        const auto remaining =
            std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now());
        const auto millis = std::clamp<long long>(remaining.count(), 0, INT_MAX);
        pollfd entry{.fd = fd, .events = events, .revents = 0};
        const int status = poll(&entry, 1, static_cast<int>(millis));
        if (status > 0) {
            return (entry.revents & events) != 0;
        }
        if (status == 0 || errno != EINTR) {
            return false;
        }
    }
    return false;
}

}  // namespace

Connection::~Connection() {
    if (fd_ >= 0) {
        close(fd_);
    }
}

Connection::Connection(Connection&& other) noexcept
    : fd_(std::exchange(other.fd_, -1)), pending_(std::move(other.pending_)) {}

Connection Connection::connect(std::string_view path, Deadline deadline) {
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (path.empty() || path.size() >= sizeof(address.sun_path) ||
        path.find('\0') != std::string_view::npos) {
        throw std::runtime_error("invalid daemon socket path");
    }
    std::ranges::copy(path, std::begin(address.sun_path));
    const auto length = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + path.size() + 1);
    const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    Connection connection(fd);
    if (fd < 0) {
        throw std::runtime_error("cannot create daemon client socket");
    }
    if (::connect(fd, reinterpret_cast<const sockaddr*>(&address), length) != 0) {
        if (errno != EINPROGRESS || !wait(fd, POLLOUT, deadline)) {
            throw std::runtime_error("cannot connect to faceidd");
        }
        int error = 0;
        socklen_t size = sizeof(error);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &size) != 0 || error != 0) {
            throw std::runtime_error("cannot connect to faceidd");
        }
    }
    return connection;
}

std::optional<Peer> Connection::peer() const {
    ucred credentials{};
    socklen_t size = sizeof(credentials);
    if (getsockopt(fd_, SOL_SOCKET, SO_PEERCRED, &credentials, &size) != 0 ||
        size != sizeof(credentials)) {
        return std::nullopt;
    }
    return Peer{.pid = credentials.pid, .uid = credentials.uid};
}

std::optional<proto::Message> Connection::read(Deadline deadline) {
    std::array<char, proto::kMaxLine> received{};
    while (Clock::now() < deadline) {
        const auto newline = pending_.find('\n');
        if (newline != std::string::npos) {
            if (newline >= proto::kMaxLine) {
                return std::nullopt;
            }
            auto message = proto::parse(std::string_view(pending_).substr(0, newline + 1));
            pending_.erase(0, newline + 1);
            return message;
        }
        if (pending_.size() >= proto::kMaxLine || !wait(fd_, POLLIN, deadline)) {
            return std::nullopt;
        }
        const auto count = recv(fd_, received.data(), received.size(), MSG_DONTWAIT);
        if (count < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) {
            continue;
        }
        if (count <= 0) {
            return std::nullopt;
        }
        pending_.append(received.data(), static_cast<std::size_t>(count));
    }
    return std::nullopt;
}

bool Connection::send(const proto::Message& message, Deadline deadline) const {
    const auto line = proto::format(message);
    if (!line) {
        return false;
    }
    std::string_view remaining(*line);
    while (!remaining.empty() && wait(fd_, POLLOUT, deadline)) {
        const auto count =
            ::send(fd_, remaining.data(), remaining.size(), MSG_NOSIGNAL | MSG_DONTWAIT);
        if (count < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) {
            continue;
        }
        if (count <= 0) {
            return false;
        }
        remaining.remove_prefix(static_cast<std::size_t>(count));
    }
    return remaining.empty();
}

bool Connection::disconnected() const {
    if (fd_ < 0) {
        return true;
    }
    pollfd entry{.fd = fd_, .events = POLLIN | POLLHUP | POLLERR, .revents = 0};
    int status = 0;
    do {
        status = poll(&entry, 1, 0);
    } while (status < 0 && errno == EINTR);
    if (status < 0) {
        return true;
    }
    if (status == 0) {
        return false;
    }
    if ((entry.revents & (POLLHUP | POLLERR | POLLNVAL)) != 0) {
        return true;
    }
    if ((entry.revents & POLLIN) != 0) {
        char byte = 0;
        const auto count = recv(fd_, &byte, 1, MSG_PEEK | MSG_DONTWAIT);
        return count == 0 ||
               (count < 0 && errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK);
    }
    return false;
}

}  // namespace faceid::ipc

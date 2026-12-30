#pragma once

#include <sys/types.h>

#include <chrono>
#include <optional>
#include <string>
#include <string_view>

#include "faceid/protocol.hpp"

namespace faceid::ipc {

using Clock = std::chrono::steady_clock;
using Deadline = Clock::time_point;

struct Peer {
    pid_t pid;
    uid_t uid;
};

class Connection {
public:
    explicit Connection(int fd) : fd_(fd) {}
    ~Connection();
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;
    Connection(Connection&& other) noexcept;
    Connection& operator=(Connection&&) = delete;

    static Connection connect(std::string_view path, Deadline deadline);
    std::optional<Peer> peer() const;
    std::optional<proto::Message> read(Deadline deadline);
    bool send(const proto::Message& message, Deadline deadline) const;
    bool disconnected() const;

private:
    int fd_;
    std::string pending_;
};

}  // namespace faceid::ipc

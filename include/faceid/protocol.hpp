// C++ helpers for the faceid line protocol. Constants live in protocol.h.
#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "faceid/protocol.h"

namespace faceid::proto {

inline constexpr std::string_view kMagic = FACEID_MAGIC;
inline constexpr std::string_view kSocketPath = FACEID_SOCKET_PATH;
inline constexpr std::size_t kMaxLine = FACEID_MAX_LINE;

// One protocol line: a verb plus key=value fields.
struct Message {
    std::string verb;
    std::map<std::string, std::string> fields;

    bool operator==(const Message&) const = default;
};

// Serialize to a full line including the trailing '\n'.
// Returns nullopt if a verb, key or value contains forbidden characters,
// or if the line would exceed kMaxLine.
std::optional<std::string> format(const Message& msg);

// Parse one line (trailing '\n' optional). Returns nullopt on any syntax
// error, wrong magic, duplicate key or over-long line.
std::optional<Message> parse(std::string_view line);

enum class AuthResult {
    Match,
    NoMatch,
    NoFace,
    SpoofSuspected,
    Timeout,
    NotEnrolled,
    CameraUnavailable,
    Busy,
    Error,
};

std::string_view to_string(AuthResult r);
std::optional<AuthResult> auth_result_from(std::string_view s);

}  // namespace faceid::proto

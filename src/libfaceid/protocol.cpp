#include "faceid/protocol.hpp"

#include <array>
#include <utility>

namespace faceid::proto {
namespace {

bool valid_value(std::string_view v) {
    if (v.empty()) return false;
    for (char c : v) {
        if (c == ' ' || c == '=' || c == '\n' || c == '\r' || c == '\0') return false;
    }
    return true;
}

bool valid_key(std::string_view k) {
    if (k.empty()) return false;
    for (char c : k) {
        if (!((c >= 'a' && c <= 'z') || c == '_')) return false;
    }
    return true;
}

bool valid_verb(std::string_view v) {
    if (v.empty()) return false;
    for (char c : v) {
        if (!(c >= 'A' && c <= 'Z')) return false;
    }
    return true;
}

constexpr std::array<std::pair<AuthResult, std::string_view>, 9> kResults{{
    {AuthResult::Match, FACEID_RESULT_MATCH},
    {AuthResult::NoMatch, FACEID_RESULT_NO_MATCH},
    {AuthResult::NoFace, FACEID_RESULT_NO_FACE},
    {AuthResult::SpoofSuspected, FACEID_RESULT_SPOOF_SUSPECTED},
    {AuthResult::Timeout, FACEID_RESULT_TIMEOUT},
    {AuthResult::NotEnrolled, FACEID_RESULT_NOT_ENROLLED},
    {AuthResult::CameraUnavailable, FACEID_RESULT_CAMERA_UNAVAILABLE},
    {AuthResult::Busy, FACEID_RESULT_BUSY},
    {AuthResult::Error, FACEID_RESULT_ERROR},
}};

}  // namespace

std::optional<std::string> format(const Message& msg) {
    if (!valid_verb(msg.verb)) return std::nullopt;

    std::string out{kMagic};
    out += ' ';
    out += msg.verb;
    for (const auto& [key, value] : msg.fields) {
        if (!valid_key(key) || !valid_value(value)) return std::nullopt;
        out += ' ';
        out += key;
        out += '=';
        out += value;
    }
    out += '\n';
    if (out.size() > kMaxLine) return std::nullopt;
    return out;
}

std::optional<Message> parse(std::string_view line) {
    if (line.size() > kMaxLine) return std::nullopt;
    if (!line.empty() && line.back() == '\n') line.remove_suffix(1);

    // Split on single spaces; empty tokens (double spaces) are an error.
    auto next_token = [&line]() -> std::optional<std::string_view> {
        if (line.empty()) return std::nullopt;
        const auto sp = line.find(' ');
        std::string_view tok = line.substr(0, sp);
        line = (sp == std::string_view::npos) ? std::string_view{} : line.substr(sp + 1);
        return tok;
    };

    const auto magic = next_token();
    if (!magic || *magic != kMagic) return std::nullopt;

    const auto verb = next_token();
    if (!verb || !valid_verb(*verb)) return std::nullopt;

    Message msg{std::string{*verb}, {}};
    while (const auto tok = next_token()) {
        const auto eq = tok->find('=');
        if (eq == std::string_view::npos) return std::nullopt;
        const auto key = tok->substr(0, eq);
        const auto value = tok->substr(eq + 1);
        if (!valid_key(key) || !valid_value(value)) return std::nullopt;
        if (!msg.fields.emplace(std::string{key}, std::string{value}).second) return std::nullopt;
    }
    return msg;
}

std::string_view to_string(AuthResult r) {
    for (const auto& [res, name] : kResults) {
        if (res == r) return name;
    }
    return FACEID_RESULT_ERROR;
}

std::optional<AuthResult> auth_result_from(std::string_view s) {
    for (const auto& [res, name] : kResults) {
        if (name == s) return res;
    }
    return std::nullopt;
}

}  // namespace faceid::proto

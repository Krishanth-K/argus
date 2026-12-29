#pragma once

#include <chrono>
#include <deque>
#include <optional>

#include "faceid/frame.hpp"
#include "faceid/protocol.hpp"

namespace faceid {

enum class Liveness { Unavailable, Live, Spoof };

struct MatchPolicy {
    float threshold;
    unsigned int required;
    unsigned int window;
};

class Decision {
public:
    using Clock = std::chrono::steady_clock;

    Decision(MatchPolicy policy, Clock::time_point deadline);
    std::optional<proto::AuthResult> observe(StreamKind stream, bool lit,
                                             std::optional<float> score, Liveness liveness,
                                             Clock::time_point now);

private:
    MatchPolicy policy_;
    Clock::time_point deadline_;
    std::deque<bool> votes_;
    unsigned int matches_ = 0;
    std::optional<proto::AuthResult> result_;
};

}  // namespace faceid

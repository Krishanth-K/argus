#include "decision.hpp"

#include <cmath>
#include <stdexcept>

namespace faceid {

Decision::Decision(MatchPolicy policy, Clock::time_point deadline)
    : policy_(policy), deadline_(deadline) {
    if (!(policy_.threshold > 0.0F && policy_.threshold <= 1.0F) || policy_.required < 2 ||
        policy_.required > policy_.window || policy_.window > 30) {
        throw std::invalid_argument("invalid face matching policy");
    }
}

std::optional<proto::AuthResult> Decision::observe(StreamKind stream, bool lit,
                                                   std::optional<float> score, Liveness liveness,
                                                   Clock::time_point now) {
    using proto::AuthResult;
    if (result_) {
        return result_;
    }
    if (now >= deadline_) {
        result_ = AuthResult::Timeout;
    } else if (liveness == Liveness::Spoof) {
        result_ = AuthResult::SpoofSuspected;
    } else if (stream == StreamKind::Ir && lit && score && std::isfinite(*score)) {
        const bool match = liveness == Liveness::Live && *score >= policy_.threshold;
        votes_.push_back(match);
        matches_ += static_cast<unsigned int>(match);
        if (votes_.size() > policy_.window) {
            matches_ -= static_cast<unsigned int>(votes_.front());
            votes_.pop_front();
        }
        if (matches_ >= policy_.required) {
            result_ = AuthResult::Match;
        }
    }
    return result_;
}

}  // namespace faceid

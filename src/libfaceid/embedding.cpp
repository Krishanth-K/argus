#include "faceid/embedding.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace faceid {

Embedding::Embedding(std::span<const float> values) : values_(values.begin(), values.end()) {
    const float norm =
        std::sqrt(std::inner_product(values_.begin(), values_.end(), values_.begin(), 0.0F));
    if (norm > 0.0F) {
        for (float& x : values_) x /= norm;
    }
}

std::optional<float> Embedding::cosine(const Embedding& other) const {
    if (values_.size() != other.values_.size()) return std::nullopt;
    return std::inner_product(values_.begin(), values_.end(), other.values_.begin(), 0.0F);
}

std::optional<float> best_match(const Embedding& probe, std::span<const Embedding> templates) {
    std::optional<float> best;
    for (const auto& t : templates) {
        if (const auto s = probe.cosine(t)) best = best ? std::max(*best, *s) : *s;
    }
    return best;
}

}  // namespace faceid

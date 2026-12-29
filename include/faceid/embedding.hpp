// Face embeddings and similarity. See docs/PLAN.md §7.2.
#pragma once

#include <optional>
#include <span>
#include <vector>

namespace faceid {

// An L2-normalized face embedding (e.g. 128-d SFace or 512-d ArcFace).
class Embedding {
public:
    Embedding() = default;
    // Copies and L2-normalizes `values`.
    explicit Embedding(std::span<const float> values);

    std::span<const float> values() const { return values_; }
    std::size_t size() const { return values_.size(); }

    // Cosine similarity in [-1, 1]. Returns nullopt if the sizes differ.
    std::optional<float> cosine(const Embedding& other) const;

private:
    std::vector<float> values_;
};

// Best cosine similarity between `probe` and any template. nullopt if
// `templates` is empty or no template has a matching size.
std::optional<float> best_match(const Embedding& probe, std::span<const Embedding> templates);

}  // namespace faceid

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <vector>

#include "faceid/embedding.hpp"

using faceid::Embedding;

namespace {
Embedding make(std::initializer_list<float> v) {
    const std::vector<float> values(v);
    return Embedding{values};
}
}  // namespace

TEST(Embedding, NormalizesOnConstruction) {
    const auto e = make({3.0F, 4.0F});
    EXPECT_FLOAT_EQ(e.values()[0], 0.6F);
    EXPECT_FLOAT_EQ(e.values()[1], 0.8F);
}

TEST(Embedding, CosineIdenticalIsOne) {
    const auto e = make({1.0F, 2.0F, 3.0F});
    EXPECT_NEAR(*e.cosine(e), 1.0F, 1e-6F);
}

TEST(Embedding, CosineOrthogonalIsZero) {
    EXPECT_NEAR(*make({1.0F, 0.0F}).cosine(make({0.0F, 5.0F})), 0.0F, 1e-6F);
}

TEST(Embedding, CosineSizeMismatchIsNullopt) {
    EXPECT_FALSE(make({1.0F, 0.0F}).cosine(make({1.0F, 0.0F, 0.0F})));
}

TEST(Embedding, BestMatchPicksMax) {
    const auto probe = make({1.0F, 0.0F});
    const std::array templates{make({0.0F, 1.0F}), make({1.0F, 1.0F})};
    EXPECT_NEAR(*faceid::best_match(probe, templates), 1.0F / std::sqrt(2.0F), 1e-6F);
    EXPECT_FALSE(faceid::best_match(probe, {}));
}

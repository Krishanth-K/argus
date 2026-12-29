#pragma once

#include <array>
#include <filesystem>
#include <memory>

#include "faceid/pipeline.hpp"

namespace faceid {

inline constexpr std::size_t kSFaceDimensions = 128;
using ModelFingerprint = std::array<unsigned char, 32>;

struct VisionModels {
    std::unique_ptr<Pipeline> pipeline;
    ModelFingerprint fingerprint;
};

// Loads YuNet and SFace. The fingerprint binds saved templates to these model files.
VisionModels load_vision_models(const std::filesystem::path& model_directory);

}  // namespace faceid

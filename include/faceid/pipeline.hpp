// Vision pipeline: detect -> align -> embed (+ liveness signals).
// FROZEN CONTRACT between the vision workstreams and the daemon.
// Change only through an ADR. See docs/PLAN.md §7.2-7.3.
#pragma once

#include <array>
#include <variant>

#include "faceid/embedding.hpp"
#include "faceid/frame.hpp"

namespace faceid {

struct Detection {
    std::array<float, 4> bbox{};                      // x, y, width, height (pixels)
    std::array<std::array<float, 2>, 5> landmarks{};  // eyes, nose, mouth corners
    float score = 0.0F;
};

// Why a frame was rejected before embedding.
enum class QualityIssue { NoFace, TooSmall, Blurry, BadPose, TooDark, TooBright };

struct FaceResult {
    Detection detection;
    Embedding embedding;
};

using FrameResult = std::variant<QualityIssue, FaceResult>;

// One frame in, one result out. Implementations own the loaded models
// (OpenCV FaceDetectorYN / FaceRecognizerSF in Phase 2).
class Pipeline {
public:
    virtual ~Pipeline() = default;
    virtual FrameResult process(const Frame& frame) = 0;
};

}  // namespace faceid

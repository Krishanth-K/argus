// Camera frame: the contract between the camera layer and the vision pipeline.
// FROZEN CONTRACT: change only through an ADR. See docs/PLAN.md §7.1.
#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <vector>

namespace faceid {

enum class StreamKind { Rgb, Ir };

enum class PixelFormat {
    Gray8,  // 1 byte per pixel (IR sensors)
    Bgr8,   // 3 bytes per pixel, OpenCV's native order
};

struct Frame {
    StreamKind kind{};
    PixelFormat format{};
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> pixels;       // row-major, no row padding
    std::chrono::microseconds timestamp{};  // since the capture session opened
    // IR only: whether the emitter lit this frame. nullopt when unknown.
    std::optional<bool> illuminated;
};

}  // namespace faceid

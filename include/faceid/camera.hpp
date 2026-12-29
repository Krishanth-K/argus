// Camera layer: discovery, capture (V4L2) and IR emitter control.
// Phase 2. See docs/PLAN.md §7.1.
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>

#include "faceid/frame.hpp"

namespace faceid {

struct CameraInfo {
    std::string path;  // e.g. "/dev/video2"
    std::string name;
    StreamKind kind{};
    std::optional<std::uint16_t> usb_vendor;
    std::optional<std::uint16_t> usb_product;
};

class CameraError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// An open capture session. Implementations are RAII: the constructor opens
// the device (and turns the emitter on), the destructor turns the emitter
// off and closes the device. Non-copyable.
class CameraSource {
public:
    virtual ~CameraSource() = default;
    CameraSource(const CameraSource&) = delete;
    CameraSource& operator=(const CameraSource&) = delete;

    [[nodiscard]] virtual const CameraInfo& info() const = 0;
    // Blocks until the next frame. Throws CameraError on failure.
    virtual Frame next_frame() = 0;

protected:
    CameraSource() = default;
    CameraSource(CameraSource&&) = default;
    CameraSource& operator=(CameraSource&&) = default;
};

// Opens an explicit V4L2 device with single-plane GREY capture and an emitter
// driven by the camera itself, as on the reference laptop.
[[nodiscard]] std::unique_ptr<CameraSource> open_v4l2_ir_camera(const std::string& device);

// Returns a device path when exactly one streaming capture node offers a GREY format.
[[nodiscard]] std::optional<std::string> find_v4l2_ir_device();

}  // namespace faceid

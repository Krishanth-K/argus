#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <limits>
#include <numeric>
#include <span>
#include <string_view>
#include <system_error>
#include <vector>

#include "faceid/camera.hpp"

namespace faceid {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

constexpr auto kFrameTimeout = 1s;
constexpr std::uint32_t kCaptureType = V4L2_BUF_TYPE_VIDEO_CAPTURE;
constexpr std::uint32_t kMemoryType = V4L2_MEMORY_MMAP;
constexpr std::uint32_t kBufferCount = 4;
constexpr std::uint32_t kReferenceWidth = 640;
constexpr std::uint32_t kReferenceHeight = 360;
constexpr std::uint32_t kReferenceFps = 15;
constexpr std::uint64_t kUnlitMean = 2;  // Same cutoff as the Phase 1 prototype.

[[noreturn]] void throw_errno(std::string_view operation, int error) {
    throw CameraError(std::string(operation) + ": " +
                      std::error_code(error, std::generic_category()).message());
}

int camera_ioctl(int fd, unsigned long request, void* argument) {
    while (true) {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): Linux ioctl ABI.
        const int result = ioctl(fd, request, argument);
        if (result >= 0 || errno != EINTR) {
            return result;
        }
    }
}

void checked_ioctl(int fd, unsigned long request, void* argument, std::string_view operation) {
    if (camera_ioctl(fd, request, argument) < 0) {
        throw_errno(operation, errno);
    }
}

class DeviceFd {
public:
    explicit DeviceFd(const std::string& path)
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): POSIX open without O_CREAT.
        : fd_(open(path.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC)) {
        if (fd_ < 0) {
            const int error = errno;
            throw_errno("open " + path, error);
        }
    }

    ~DeviceFd() { close(fd_); }
    DeviceFd(const DeviceFd&) = delete;
    DeviceFd& operator=(const DeviceFd&) = delete;
    DeviceFd(DeviceFd&&) = delete;
    DeviceFd& operator=(DeviceFd&&) = delete;

    [[nodiscard]] int get() const { return fd_; }

private:
    int fd_;
};

class MappedBuffer {
public:
    MappedBuffer(int fd, std::size_t length, off_t offset)
        : length_(length),
          address_(mmap(nullptr, length, PROT_READ | PROT_WRITE, MAP_SHARED, fd, offset)) {
        if (address_ == MAP_FAILED) {
            throw_errno("mmap", errno);
        }
    }

    ~MappedBuffer() { munmap(address_, length_); }
    MappedBuffer(const MappedBuffer&) = delete;
    MappedBuffer& operator=(const MappedBuffer&) = delete;
    MappedBuffer(MappedBuffer&&) = delete;
    MappedBuffer& operator=(MappedBuffer&&) = delete;

    [[nodiscard]] std::span<const std::uint8_t> bytes() const {
        return {static_cast<const std::uint8_t*>(address_), length_};
    }

private:
    std::size_t length_;
    void* address_;
};

CameraInfo describe_device(int fd, const std::string& path) {
    v4l2_capability caps{};
    checked_ioctl(fd, VIDIOC_QUERYCAP, &caps, "VIDIOC_QUERYCAP");
    const auto device_caps =
        (caps.capabilities & V4L2_CAP_DEVICE_CAPS) != 0 ? caps.device_caps : caps.capabilities;
    constexpr std::uint32_t required_caps = V4L2_CAP_VIDEO_CAPTURE | V4L2_CAP_STREAMING;
    if ((device_caps & required_caps) != required_caps) {
        throw CameraError(path + " does not support single-plane V4L2 capture with streaming");
    }

    const std::span card(caps.card);
    return {
        .path = path,
        .name = std::string(card.begin(), std::ranges::find(card, 0)),
        .kind = StreamKind::Ir,
        .usb_vendor = std::nullopt,
        .usb_product = std::nullopt,
    };
}

bool offers_ir_format(int fd) {
    v4l2_fmtdesc format{};
    format.type = kCaptureType;
    while (camera_ioctl(fd, VIDIOC_ENUM_FMT, &format) == 0) {
        if (format.pixelformat == V4L2_PIX_FMT_GREY) {
            return true;
        }
        ++format.index;
    }
    return false;
}

// A driver may adjust the requested dimensions or pad each row.
std::uint64_t required_frame_bytes(const v4l2_pix_format& format) {
    const auto preceding_rows =
        static_cast<std::uint64_t>(format.bytesperline) * (format.height - 1);
    return preceding_rows + format.width;
}

v4l2_pix_format configure_grey_format(int fd) {
    v4l2_format format{.type = kCaptureType, .fmt = {.pix = {}}};
    checked_ioctl(fd, VIDIOC_G_FMT, &format, "VIDIOC_G_FMT");
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-union-access): kCaptureType selects pix.
    auto& pixels = format.fmt.pix;
    // Setting the format incurs a round trip to the camera even when the mode is unchanged.
    if (pixels.width != kReferenceWidth || pixels.height != kReferenceHeight ||
        pixels.pixelformat != V4L2_PIX_FMT_GREY || pixels.field != V4L2_FIELD_NONE) {
        pixels = {};
        pixels.width = kReferenceWidth;
        pixels.height = kReferenceHeight;
        pixels.pixelformat = V4L2_PIX_FMT_GREY;
        pixels.field = V4L2_FIELD_NONE;
        checked_ioctl(fd, VIDIOC_S_FMT, &format, "VIDIOC_S_FMT");
    }
    if (pixels.pixelformat != V4L2_PIX_FMT_GREY || pixels.field != V4L2_FIELD_NONE ||
        pixels.width == 0 || pixels.height == 0 || pixels.width > std::numeric_limits<int>::max() ||
        pixels.height > std::numeric_limits<int>::max() || pixels.bytesperline < pixels.width ||
        required_frame_bytes(pixels) > pixels.sizeimage) {
        throw CameraError("camera did not negotiate a usable progressive GREY format");
    }
    return pixels;
}

void request_reference_frame_rate(int fd) {
    v4l2_streamparm params{.type = kCaptureType, .parm = {.capture = {}}};
    if (camera_ioctl(fd, VIDIOC_G_PARM, &params) < 0) {
        const int error = errno;
        if (error == EINVAL || error == ENOTTY) {
            return;  // This device leaves the frame interval at its default.
        }
        throw_errno("VIDIOC_G_PARM", error);
    }
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-union-access): kCaptureType selects capture.
    auto& capture = params.parm.capture;
    const auto interval = capture.timeperframe;
    const bool already_at_reference_rate =
        interval.numerator != 0 &&
        interval.denominator == static_cast<std::uint64_t>(interval.numerator) * kReferenceFps;
    if ((capture.capability & V4L2_CAP_TIMEPERFRAME) != 0 && !already_at_reference_rate) {
        capture.timeperframe = {.numerator = 1, .denominator = kReferenceFps};
        checked_ioctl(fd, VIDIOC_S_PARM, &params, "VIDIOC_S_PARM");
    }
}

v4l2_buffer capture_buffer(std::uint32_t index = 0) {
    v4l2_buffer buffer{};
    buffer.type = kCaptureType;
    buffer.memory = kMemoryType;
    buffer.index = index;
    return buffer;
}

void wait_for_frame(int fd, Clock::time_point deadline) {
    constexpr unsigned int error_events = POLLERR | POLLHUP | POLLNVAL;
    constexpr unsigned int readable_event = POLLIN;
    pollfd device{.fd = fd, .events = POLLIN, .revents = 0};
    while (true) {
        const auto time_left =
            std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now());
        if (time_left <= 0ms) {
            throw CameraError("timed out waiting for an IR frame");
        }
        const int ready = poll(&device, 1, static_cast<int>(time_left.count()));
        if (ready < 0) {
            const int error = errno;
            if (error == EINTR) {
                continue;
            }
            throw_errno("poll", error);
        }
        const auto events = static_cast<unsigned int>(device.revents);
        if ((events & error_events) != 0) {
            throw CameraError("V4L2 camera stream failed");
        }
        if ((events & readable_event) != 0) {
            return;
        }
    }
}

class V4l2IrCamera final : public CameraSource {
public:
    explicit V4l2IrCamera(const std::string& device)
        : fd_(device),
          info_(describe_device(fd_.get(), device)),
          format_(configure_grey_format(fd_.get())) {
        request_reference_frame_rate(fd_.get());
        map_buffers();
        int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        // Streaming itself powers the emitter on the reference camera.
        checked_ioctl(fd_.get(), VIDIOC_STREAMON, &type, "VIDIOC_STREAMON");
    }

    ~V4l2IrCamera() override {
        int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        camera_ioctl(fd_.get(), VIDIOC_STREAMOFF, &type);
    }

    V4l2IrCamera(const V4l2IrCamera&) = delete;
    V4l2IrCamera& operator=(const V4l2IrCamera&) = delete;
    V4l2IrCamera(V4l2IrCamera&&) = delete;
    V4l2IrCamera& operator=(V4l2IrCamera&&) = delete;

    [[nodiscard]] const CameraInfo& info() const override { return info_; }

    Frame next_frame() override {
        const auto deadline = Clock::now() + kFrameTimeout;
        Frame frame{
            .kind = StreamKind::Ir,
            .format = PixelFormat::Gray8,
            .width = static_cast<int>(format_.width),
            .height = static_cast<int>(format_.height),
            .pixels =
                std::vector<std::uint8_t>(static_cast<std::size_t>(format_.width) * format_.height),
            .timestamp = {},
            .illuminated = std::nullopt,
        };
        while (true) {
            wait_for_frame(fd_.get(), deadline);
            auto buffer = capture_buffer();
            // Retry through poll to keep EAGAIN and EINTR within the same deadline.
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg): Linux ioctl ABI.
            if (ioctl(fd_.get(), VIDIOC_DQBUF, static_cast<void*>(&buffer)) < 0) {
                const int error = errno;
                if (error == EAGAIN || error == EINTR) {
                    continue;
                }
                throw_errno("VIDIOC_DQBUF", error);
            }
            frame.timestamp =
                std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - opened_at_);
            if (buffer.index >= buffers_.size()) {
                throw CameraError("VIDIOC_DQBUF returned an invalid buffer index");
            }
            const auto bytes = buffers_.at(buffer.index).bytes();
            if ((buffer.flags & V4L2_BUF_FLAG_ERROR) != 0 ||
                buffer.bytesused < required_frame_bytes(format_) ||
                buffer.bytesused > bytes.size()) {
                queue_buffer(buffer.index);
                previous_.reset();
                continue;
            }
            copy_pixels(bytes, frame.pixels);
            queue_buffer(buffer.index);
            frame.illuminated = classify_illumination(frame.pixels, buffer.sequence);
            return frame;
        }
    }

private:
    void queue_buffer(std::uint32_t index) const {
        auto buffer = capture_buffer(index);
        checked_ioctl(fd_.get(), VIDIOC_QBUF, &buffer, "VIDIOC_QBUF");
    }

    void map_buffers() {
        v4l2_requestbuffers request{};
        request.count = kBufferCount;
        request.type = kCaptureType;
        request.memory = kMemoryType;
        checked_ioctl(fd_.get(), VIDIOC_REQBUFS, &request, "VIDIOC_REQBUFS");
        if (request.count == 0) {
            throw CameraError("V4L2 allocated no capture buffers");
        }
        for (std::uint32_t index = 0; index < request.count; ++index) {
            auto buffer = capture_buffer(index);
            checked_ioctl(fd_.get(), VIDIOC_QUERYBUF, &buffer, "VIDIOC_QUERYBUF");
            if (buffer.length < required_frame_bytes(format_)) {
                throw CameraError("V4L2 capture buffer is too small for the negotiated format");
            }
            // NOLINTNEXTLINE(cppcoreguidelines-pro-type-union-access): kMemoryType selects offset.
            const auto offset = static_cast<off_t>(buffer.m.offset);
            buffers_.emplace_back(fd_.get(), buffer.length, offset);
            queue_buffer(index);
        }
    }

    void copy_pixels(std::span<const std::uint8_t> source, std::span<std::uint8_t> dest) const {
        const std::size_t width = format_.width;
        const std::size_t stride = format_.bytesperline;
        // Copy before requeueing the buffer so the driver cannot overwrite it mid-copy.
        for (std::size_t row = 0; row < format_.height; ++row) {
            std::ranges::copy(source.subspan(row * stride, width),
                              dest.subspan(row * width, width).begin());
        }
    }

    std::optional<bool> classify_illumination(std::span<const std::uint8_t> pixels,
                                              std::uint32_t sequence) {
        const auto sum = std::accumulate(pixels.begin(), pixels.end(), std::uint64_t{0});
        const bool bright = sum >= kUnlitMean * pixels.size();
        std::optional<bool> illuminated;
        // Sequence gaps can hide a strobe transition, so establish it again on the next pair.
        if (previous_ && sequence == previous_->sequence + std::uint32_t{1} &&
            bright != previous_->bright) {
            illuminated = bright;
        }
        previous_ = BrightnessSample{.sequence = sequence, .bright = bright};
        return illuminated;
    }

    struct BrightnessSample {
        std::uint32_t sequence;
        bool bright;
    };

    const Clock::time_point opened_at_ = Clock::now();
    DeviceFd fd_;
    CameraInfo info_;
    v4l2_pix_format format_;
    std::deque<MappedBuffer> buffers_;
    std::optional<BrightnessSample> previous_;
};

}  // namespace

std::unique_ptr<CameraSource> open_v4l2_ir_camera(const std::string& device) {
    return std::make_unique<V4l2IrCamera>(device);
}

std::optional<std::string> find_v4l2_ir_device() {
    std::error_code error;
    auto entries = std::filesystem::directory_iterator("/sys/class/video4linux", error);
    std::optional<std::string> found;
    for (; !error && entries != std::filesystem::directory_iterator{}; entries.increment(error)) {
        const auto name = entries->path().filename().string();
        if (!name.starts_with("video")) {
            continue;
        }
        const auto device = "/dev/" + name;
        try {
            const DeviceFd fd(device);
            static_cast<void>(describe_device(fd.get(), device));
            if (offers_ir_format(fd.get())) {
                if (found) {
                    return std::nullopt;
                }
                found = device;
            }
        } catch (const CameraError&) {
            // Metadata nodes and inaccessible devices are outside the capture set.
        }
    }
    return error ? std::nullopt : found;
}

}  // namespace faceid

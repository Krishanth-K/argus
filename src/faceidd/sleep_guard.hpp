#pragma once

#include <systemd/sd-bus.h>

#include <chrono>
#include <memory>
#include <optional>

namespace faceid {

// Linux BOOTTIME includes time suspended, whereas steady_clock does not.
using SleepOffset = std::optional<std::chrono::nanoseconds>;

class SleepGuard {
public:
    SleepGuard();
    ~SleepGuard() = default;
    SleepGuard(SleepGuard&&) = delete;
    SleepGuard& operator=(SleepGuard&&) = delete;
    SleepGuard(const SleepGuard&) = delete;
    SleepGuard& operator=(const SleepGuard&) = delete;
    [[nodiscard]] bool awake(bool check_property);

private:
    SleepOffset before_;
    std::unique_ptr<sd_bus, decltype(&sd_bus_unref)> bus_{nullptr, sd_bus_unref};
};

inline bool stayed_awake(SleepOffset before, SleepOffset after) {
    // Allow scheduling jitter between the two clock reads.
    return before && after && std::chrono::abs(*after - *before) < std::chrono::milliseconds(10);
}

}  // namespace faceid

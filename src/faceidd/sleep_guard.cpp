#include "sleep_guard.hpp"

#include <ctime>

namespace faceid {
namespace {
constexpr auto login = "org.freedesktop.login1";
constexpr auto manager = "org.freedesktop.login1.Manager";
constexpr auto path = "/org/freedesktop/login1";

SleepOffset clock_offset() {
    timespec boot{};
    const auto monotonic = std::chrono::steady_clock::now().time_since_epoch();
    if (clock_gettime(CLOCK_BOOTTIME, &boot) != 0) {
        return std::nullopt;
    }
    return std::chrono::seconds(boot.tv_sec) + std::chrono::nanoseconds(boot.tv_nsec) - monotonic;
}
}  // namespace

SleepGuard::SleepGuard() {
    sd_bus* raw = nullptr;
    if (sd_bus_open_system(&raw) < 0) {
        return;
    }
    bus_.reset(raw);
    // Both edges invalidate this attempt, including a cancelled suspend.
    const auto invalidate = [](sd_bus_message*, void* data, sd_bus_error*) {
        static_cast<SleepGuard*>(data)->before_.reset();
        return 0;
    };
    before_ = clock_offset();
    if (sd_bus_set_method_call_timeout(raw, 250000) < 0 ||
        sd_bus_match_signal(raw, nullptr, login, path, manager, "PrepareForSleep", invalidate,
                            this) < 0) {
        before_.reset();
    }
}

bool SleepGuard::awake(bool check_property) {
    if (!before_) {
        return false;
    }
    if (check_property) {
        int preparing = 1;
        if (sd_bus_get_property_trivial(bus_.get(), login, path, manager, "PreparingForSleep",
                                        nullptr, SD_BUS_TYPE_BOOLEAN, &preparing) < 0 ||
            preparing != 0) {
            before_.reset();
            return false;
        }
    }
    // Drain only pending messages while capturing. Never wait for a sleep signal.
    int pending = 1;
    while (pending > 0 && before_) {
        pending = sd_bus_process(bus_.get(), nullptr);
    }
    if (pending < 0 || !stayed_awake(before_, clock_offset())) {
        before_.reset();
        return false;
    }
    return true;
}
}  // namespace faceid

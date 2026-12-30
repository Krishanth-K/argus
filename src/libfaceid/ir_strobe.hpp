#pragma once

#include <cmath>
#include <cstdint>
#include <optional>

namespace faceid {

// Classifies alternating lit/unlit IR frames by relative brightness delta
// rather than an absolute black floor, so indoor/ambient IR does not blind
// the classifier (matching prototype/scripts/camera_probe.py's FLIP_DELTA).
class IrStrobeClassifier {
public:
    static constexpr double kMinStrobeDelta = 8.0;

    std::optional<bool> observe(double mean_brightness, std::uint32_t sequence) {
        std::optional<bool> illuminated;
        if (previous_ && sequence == previous_->sequence + std::uint32_t{1}) {
            const double delta = mean_brightness - previous_->mean;
            if (std::abs(delta) >= kMinStrobeDelta) {
                const int direction = delta > 0.0 ? 1 : -1;
                // Require direction alternation so a monotonic ramp is not called a strobe.
                if (last_direction_ == 0 || direction != last_direction_) {
                    illuminated = direction > 0;
                    last_direction_ = direction;
                } else {
                    last_direction_ = 0;
                }
            } else {
                last_direction_ = 0;
            }
        } else {
            last_direction_ = 0;
        }
        previous_ = Sample{.sequence = sequence, .mean = mean_brightness};
        return illuminated;
    }

private:
    struct Sample {
        std::uint32_t sequence;
        double mean;
    };

    std::optional<Sample> previous_;
    int last_direction_ = 0;
};

}  // namespace faceid

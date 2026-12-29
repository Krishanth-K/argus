#pragma once

#include <chrono>
#include <filesystem>
#include <map>
#include <optional>
#include <string>

#include "decision/decision.hpp"

namespace faceid {

struct EmitterLimits {
    double min_mean_delta;
    double min_spatial_deviation;
};

struct DaemonConfig {
    std::filesystem::path model_directory = FACEID_DEFAULT_MODEL_DIR;
    std::filesystem::path template_directory = "/var/lib/faceid";
    std::filesystem::path key_file = FACEID_DEFAULT_KEY_PATH;
    std::string ir_device = "/dev/video2";
    std::chrono::milliseconds timeout{4000};
    MatchPolicy match{.threshold = 0.70F, .required = 2, .window = 3};
    unsigned int max_attempts = 5;
    bool auth_enabled = false;
    std::optional<EmitterLimits> emitter;
    std::map<std::string, bool, std::less<>> services;
};

DaemonConfig load_config(const std::filesystem::path& path, bool resolve_camera = true);

}  // namespace faceid

#include "config.hpp"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <stdexcept>
#include <string_view>
#include <toml++/toml.hpp>

#include "faceid/camera.hpp"

namespace faceid {
namespace {

template <typename Value>
Value setting(const toml::table& config, std::string_view path, Value fallback) {
    const auto node = config.at_path(path);
    if (!node) {
        return fallback;
    }
    const auto value = node.value<Value>();
    if (!value) {
        throw std::runtime_error("invalid value for " + std::string(path));
    }
    return *value;
}

unsigned int bounded(const toml::table& config, std::string_view path, std::int64_t fallback,
                     std::int64_t low, std::int64_t high) {
    const auto value = setting(config, path, fallback);
    if (value < low || value > high) {
        throw std::runtime_error("out-of-range value for " + std::string(path));
    }
    return static_cast<unsigned int>(value);
}

std::filesystem::path absolute_path(const toml::table& config, std::string_view setting_name,
                                    const std::filesystem::path& default_path) {
    const auto path = setting(config, setting_name, default_path.string());
    if (path.find('\0') != std::string::npos || !std::filesystem::path(path).is_absolute()) {
        throw std::runtime_error("expected absolute path for " + std::string(setting_name));
    }
    return path;
}

}  // namespace

DaemonConfig load_config(const std::filesystem::path& path, bool resolve_camera) {
    const auto config = toml::parse_file(path.string());
    DaemonConfig result;
    result.ir_device = setting(config, "camera.ir_device", result.ir_device);
    if (result.ir_device.empty() && resolve_camera) {
        const auto device = find_v4l2_ir_device();
        if (!device) {
            throw std::runtime_error(
                "set camera.ir_device when IR autodetection is unavailable or ambiguous");
        }
        result.ir_device = *device;
    } else if (!result.ir_device.empty() &&
               (result.ir_device.find('\0') != std::string::npos ||
                !std::filesystem::path(result.ir_device).is_absolute())) {
        throw std::runtime_error("expected an absolute path for camera.ir_device");
    }
    result.model_directory = absolute_path(config, "paths.models", result.model_directory);
    result.template_directory = absolute_path(config, "paths.templates", result.template_directory);
    result.key_file = absolute_path(config, "paths.key", result.key_file);
    if (setting(config, "paths.tpm_credential", false)) {
        const char* credentials = std::getenv("CREDENTIALS_DIRECTORY");
        if (resolve_camera &&
            (credentials == nullptr || !std::filesystem::path(credentials).is_absolute())) {
            throw std::runtime_error("systemd did not supply the TPM-backed template credential");
        }
        if (credentials != nullptr) {
            result.key_file = std::filesystem::path(credentials) / "faceid.key";
        }
    }
    if (setting(config, "emitter.enabled", false)) {
        throw std::runtime_error("this camera implementation requires an automatic IR emitter");
    }
    result.timeout =
        std::chrono::milliseconds(bounded(config, "auth.timeout_ms", 4000, 250, 10000));
    result.match.required = bounded(config, "auth.frames_required", 2, 2, 30);
    result.match.window = bounded(config, "auth.frames_window", 3, 2, 30);
    result.max_attempts = bounded(config, "auth.max_attempts", 5, 1, 50);
    const auto threshold = setting(config, "thresholds.ir", 0.70);
    if (!(threshold > 0.0 && threshold <= 1.0) || result.match.required > result.match.window) {
        throw std::runtime_error("invalid IR matching policy");
    }
    result.match.threshold = static_cast<float>(threshold);
    result.auth_enabled = setting(config, "auth.enabled", false);

    const auto mean = setting(config, "thresholds.min_emitter_delta", 0.0);
    const auto deviation = setting(config, "thresholds.min_emitter_deviation", 0.0);
    if ((mean != 0.0 && !(mean > 0.0 && mean < 255.0)) ||
        (deviation != 0.0 && !(deviation > 0.0 && deviation < 128.0))) {
        throw std::runtime_error("IR emitter threshold is out of range");
    }
    if (mean > 0.0 && deviation > 0.0) {
        result.emitter = EmitterLimits{.min_mean_delta = mean, .min_spatial_deviation = deviation};
    }
    if (result.auth_enabled && !result.emitter) {
        throw std::runtime_error("face authentication requires validated IR liveness thresholds");
    }
    if (const auto services = config["services"]; services) {
        if (const auto* table = services.as_table(); table != nullptr) {
            for (const auto& [service, value] : *table) {
                if (!value.is_boolean() || service.str().empty() || service.str().size() > 64) {
                    throw std::runtime_error("expected a Boolean per PAM service");
                }
                result.services.emplace(service.str(), value.value_or(false));
            }
        } else {
            throw std::runtime_error("invalid services table");
        }
    }
    return result;
}

}  // namespace faceid

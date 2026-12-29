#include "config_command.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <toml++/toml.hpp>

#include "config.hpp"

namespace {

bool editable(std::string_view key) {
    constexpr std::array<std::string_view, 14> keys{
        "camera.ir_device",
        "paths.models",
        "paths.templates",
        "paths.key",
        "paths.tpm_credential",
        "emitter.enabled",
        "auth.enabled",
        "auth.timeout_ms",
        "auth.frames_required",
        "auth.frames_window",
        "auth.max_attempts",
        "thresholds.ir",
        "thresholds.min_emitter_delta",
        "thresholds.min_emitter_deviation",
    };
    if (key.starts_with("services.")) {
        const auto name = key.substr(9);
        return !name.empty() && name.size() <= 64 && std::ranges::all_of(name, [](char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                   c == '_' || c == '-';
        });
    }
    return std::ranges::find(keys, key) != keys.end();
}

class PendingConfig {
public:
    explicit PendingConfig(const std::filesystem::path& location)
        : path_((location.parent_path() / ".faceid-config-XXXXXX").string()),
          fd_(mkostemp(path_.data(), O_CLOEXEC)) {
        if (fd_ < 0) {
            throw std::runtime_error("could not create a temporary configuration");
        }
    }

    ~PendingConfig() {
        if (!path_.empty()) {
            unlink(path_.c_str());
        }
        close(fd_);
    }

    PendingConfig(const PendingConfig&) = delete;
    PendingConfig& operator=(const PendingConfig&) = delete;
    PendingConfig(PendingConfig&&) = delete;
    PendingConfig& operator=(PendingConfig&&) = delete;

    void publish(const std::filesystem::path& destination, std::string_view text, mode_t mode) {
        while (!text.empty()) {
            const auto count = write(fd_, text.data(), text.size());
            if (count < 0 && errno == EINTR) {
                continue;
            }
            if (count <= 0) {
                throw std::runtime_error("could not write the configuration");
            }
            text.remove_prefix(static_cast<std::size_t>(count));
        }
        if (fchmod(fd_, mode & 0777U) != 0 || fsync(fd_) != 0) {
            throw std::runtime_error("could not save the configuration");
        }
        static_cast<void>(faceid::load_config(path_, false));
        if (rename(path_.c_str(), destination.c_str()) != 0) {
            throw std::runtime_error("could not replace the configuration");
        }
        path_.clear();
    }

private:
    std::string path_;
    int fd_;
};

}  // namespace

int config_command(std::span<char*> args) {
    std::filesystem::path path = FACEID_DEFAULT_CONFIG_PATH;
    if (args.size() >= 2 && std::string_view(args.front()) == "--file") {
        path = std::filesystem::absolute(args[1]);
        args = args.subspan(2);
    }
    if (args.size() == 2 && std::string_view(args.front()) == "get") {
        const auto config = toml::parse_file(path.string());
        const auto value = config.at_path(args.back());
        if (!value) {
            throw std::runtime_error("configuration key is unset");
        }
        std::cout << value << '\n';
        return 0;
    }
    if (args.size() != 3 || std::string_view(args.front()) != "set") {
        std::cerr << "usage: faceid config [--file FILE] get KEY | set KEY TOML_VALUE\n";
        return 2;
    }
    const std::string_view key(args[1]);
    if (!editable(key)) {
        throw std::runtime_error("unknown or unsupported configuration key");
    }
    struct stat file{};
    struct stat parent{};
    if (lstat(path.c_str(), &file) != 0 || !S_ISREG(file.st_mode) || file.st_uid != geteuid() ||
        (file.st_mode & 0022U) != 0 || lstat(path.parent_path().c_str(), &parent) != 0 ||
        !S_ISDIR(parent.st_mode) || parent.st_uid != geteuid() || (parent.st_mode & 0022U) != 0) {
        throw std::runtime_error("the configuration and its directory must have a trusted owner");
    }
    const auto input = toml::parse(std::string("value = ") + args.back());
    const auto* value = input.get("value");
    if (input.size() != 1 || value == nullptr || !value->is_value()) {
        throw std::runtime_error("expected a TOML scalar value");
    }
    auto config = toml::parse_file(path.string());
    const auto split = key.find('.');
    const auto section = key.substr(0, split);
    if (!config.contains(section)) {
        config.insert(section, toml::table{});
    }
    auto* table = config[section].as_table();
    if (table == nullptr) {
        throw std::runtime_error("expected a TOML table");
    }
    table->insert_or_assign(key.substr(split + 1), *value);
    std::ostringstream output;
    output << config << '\n';
    PendingConfig(path).publish(path, output.str(), file.st_mode);
    return 0;
}

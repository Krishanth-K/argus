// `faceid` CLI: enroll, test, list, remove, config, doctor, models.
// See docs/PLAN.md §7.10.
#include <pwd.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <format>
#include <iostream>
#include <numeric>
#include <optional>
#include <ratio>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>

#include "config_command.hpp"
#include "faceid/camera.hpp"
#include "faceid/ipc.hpp"
#include "faceid/store.hpp"

namespace {

constexpr auto* kDefaultIrDevice = "/dev/video2";
constexpr int kCameraSamples = 30;
constexpr std::string_view kCameraUsage = "usage: faceid doctor --camera [DEVICE]\n";

struct Command {
    std::string_view name;
    std::string_view help;
};

constexpr Command kCommands[] = {
    {"enroll", "Enroll IR samples [--user USER] [--label LABEL]"},
    {"test", "Measure the IR match score [--user USER]"},
    {"list", "List enrolled labels [--user USER]"},
    {"remove", "Remove a label or all templates [--user USER] [--label LABEL]"},
    {"doctor", "Check the daemon or the IR camera [--camera [DEVICE]]"},
    {"config", "Read or set configuration values"},
    {"models", "Download face models and verify checksums (fetch)"},
};

void usage() {
    std::cerr << "usage: faceid [--socket PATH] <command> [args]\n\ncommands:\n";
    for (const auto& c : kCommands) {
        std::cerr << std::format("  {:8} {}\n", c.name, c.help);
    }
}

int check_camera(const char* device) {
    try {
        auto camera = faceid::open_v4l2_ir_camera(device);
        auto frame = camera->next_frame();
        const auto first_frame = frame.timestamp;
        std::optional<std::chrono::microseconds> first_lit;
        int lit = 0;
        int unlit = 0;
        double min_mean = 255.0;
        double max_mean = 0.0;
        double sum_means = 0.0;
        double max_delta = 0.0;
        std::optional<double> previous_mean;
        for (int index = 0; index < kCameraSamples; ++index) {
            if (index != 0) {
                frame = camera->next_frame();
            }
            const auto pixel_sum =
                std::accumulate(frame.pixels.begin(), frame.pixels.end(), std::uint64_t{0});
            const double mean = frame.pixels.empty() ? 0.0
                                                     : static_cast<double>(pixel_sum) /
                                                           static_cast<double>(frame.pixels.size());
            min_mean = std::min(min_mean, mean);
            max_mean = std::max(max_mean, mean);
            sum_means += mean;
            if (previous_mean) {
                max_delta = std::max(max_delta, std::abs(mean - *previous_mean));
            }
            previous_mean = mean;
            if (frame.illuminated == true) {
                ++lit;
                if (!first_lit) {
                    first_lit = frame.timestamp;
                }
            } else if (frame.illuminated == false) {
                ++unlit;
            }
        }
        camera.reset();

        const std::chrono::duration<double> elapsed = frame.timestamp - first_frame;
        using Milliseconds = std::chrono::duration<double, std::milli>;
        const double fps = elapsed.count() > 0.0 ? (kCameraSamples - 1) / elapsed.count() : 0.0;
        const int unknown = kCameraSamples - lit - unlit;
        const double avg_mean = sum_means / kCameraSamples;
        std::cout << std::format("{}: {} x {} GREY, {:.1f} fps\n", device, frame.width,
                                 frame.height, fps)
                  << std::format("First frame: {:.0f} ms\n", Milliseconds(first_frame).count())
                  << std::format(
                         "Mean brightness: {:.1f} (range {:.1f}..{:.1f}, max delta {:.1f})\n",
                         avg_mean, min_mean, max_mean, max_delta)
                  << std::format("IR frames: {} lit, {} unlit, {} unknown\n", lit, unlit, unknown);
        if (!first_lit || unlit == 0) {
            std::cerr << "Could not confirm the IR strobe.\n";
            return 1;
        }
        std::cout << std::format("First confirmed lit frame: {:.0f} ms\n",
                                 Milliseconds(*first_lit).count());
        return 0;
    } catch (const faceid::CameraError& error) {
        std::cerr << std::format("{}: {}\n", device, error.what());
        return 1;
    }
}

int doctor(std::span<char*> args) {
    if (args.size() == 1 && std::string_view(args.front()) == "--help") {
        std::cout << kCameraUsage;
        return 0;
    }
    if (!args.empty() && std::string_view(args.front()) == "--camera") {
        if (args.size() == 1) {
            return check_camera(kDefaultIrDevice);
        }
        if (args.size() == 2) {
            const std::string_view device(args.back());
            if (!device.empty() && !device.starts_with('-')) {
                return check_camera(args.back());
            }
        }
    }
    std::cerr << kCameraUsage;
    return 2;
}

std::string current_account() {
    if (geteuid() == 0) {
        if (const char* user = std::getenv("SUDO_USER"); user != nullptr) {
            return user;
        }
    }
    if (const auto* entry = getpwuid(getuid()); entry != nullptr) {
        return entry->pw_name;
    }
    throw std::runtime_error("could not resolve the current account");
}

int run_request(std::string_view socket_path, const faceid::proto::Message& request,
                bool explicit_socket) {
    using namespace std::chrono_literals;
    using faceid::ipc::Clock;

    const auto connection = Clock::now() + 3s;
    auto client = faceid::ipc::Connection::connect(socket_path, connection);
    const auto peer = client.peer();
    if (!peer || (peer->uid != 0 && (!explicit_socket || peer->uid != geteuid()))) {
        throw std::runtime_error("unexpected daemon socket owner");
    }
    if (!client.send(request, connection)) {
        throw std::runtime_error("could not send the request to faceidd");
    }
    const auto deadline = Clock::now() + (request.verb == FACEID_VERB_ENROLL ? 65s : 7s);
    while (const auto reply = client.read(deadline)) {
        if (reply->verb == FACEID_VERB_ERR) {
            const auto code = reply->fields.find("code");
            std::cerr << "faceidd: " << (code == reply->fields.end() ? "error" : code->second)
                      << '\n';
            return 1;
        }
        if (reply->verb == FACEID_VERB_PROGRESS && request.verb == FACEID_VERB_ENROLL) {
            const auto pose = reply->fields.find("pose");
            if (pose != reply->fields.end()) {
                auto direction = pose->second;
                std::ranges::replace(direction, '_', ' ');
                std::cout << "Look " << direction << '\n' << std::flush;
            }
            continue;
        }
        if (reply->verb != FACEID_VERB_OK) {
            throw std::runtime_error("invalid daemon reply");
        }
        if (request.verb == FACEID_VERB_AUTH) {
            const auto score = reply->fields.find("score");
            if (score != reply->fields.end()) {
                std::cout << "Best IR cosine score: " << score->second << '\n';
                return 0;
            }
            const auto result = reply->fields.find("result");
            std::cerr << "No score: " << (result == reply->fields.end() ? "error" : result->second)
                      << '\n';
            return 1;
        }
        if (request.verb == FACEID_VERB_LIST) {
            const auto labels = reply->fields.find("labels");
            std::cout << (labels == reply->fields.end() ? "No enrolled labels." : labels->second)
                      << '\n';
        } else if (request.verb == FACEID_VERB_STATUS) {
            const auto authentication = reply->fields.find("authentication");
            std::cout << "Daemon reachable. PAM authentication: "
                      << (authentication == reply->fields.end() ? "unknown"
                                                                : authentication->second)
                      << '\n';
        } else {
            std::cout << (request.verb == FACEID_VERB_ENROLL ? "Enrollment saved."
                                                             : "Templates removed.")
                      << '\n';
        }
        return 0;
    }
    throw std::runtime_error("faceidd disconnected or timed out");
}

int manage_templates(std::string_view command, std::span<char*> args, std::string_view socket,
                     bool explicit_socket) {
    std::optional<std::string> user;
    std::optional<std::string> label;
    for (std::size_t index = 0; index < args.size(); index += 2) {
        if (index + 1 >= args.size()) {
            usage();
            return 2;
        }
        const std::string_view option(args[index]);
        if (option == "--user" && !user) {
            user = args[index + 1];
        } else if (option == "--label" && !label && (command == "enroll" || command == "remove")) {
            label = args[index + 1];
        } else {
            usage();
            return 2;
        }
    }
    const auto account = user ? *user : current_account();
    if (!faceid::store::valid_account_name(account) ||
        (label && !faceid::store::valid_label(*label))) {
        throw std::runtime_error("invalid account or label");
    }
    faceid::proto::Message request{.verb = FACEID_VERB_LIST, .fields = {{"user", account}}};
    if (command == "enroll") {
        request.verb = FACEID_VERB_ENROLL;
        request.fields.emplace("label", label.value_or("default"));
    } else if (command == "remove") {
        request.verb = FACEID_VERB_REMOVE;
        if (label) {
            request.fields.emplace("label", *label);
        }
    } else if (command == "test") {
        request.verb = FACEID_VERB_AUTH;
        request.fields.emplace("service", "faceid-diagnostic");
        request.fields.emplace("timeout_ms", "4000");
        request.fields.emplace("require_ir", "1");
    }
    return run_request(socket, request, explicit_socket);
}

int run(std::span<char*> args) {
    std::string_view socket = FACEID_SOCKET_PATH;
    bool explicit_socket = false;
    if (args.size() >= 2 && std::string_view(args.front()) == "--socket") {
        socket = args[1];
        explicit_socket = true;
        args = args.subspan(2);
    }
    if (args.empty()) {
        usage();
        return 2;
    }
    const std::string_view cmd = args.front();
    args = args.subspan(1);
    if (cmd == "doctor") {
        return args.empty() ? run_request(socket, {.verb = FACEID_VERB_STATUS, .fields = {}},
                                          explicit_socket)
                            : doctor(args);
    }
    if (cmd == "enroll" || cmd == "test" || cmd == "list" || cmd == "remove") {
        return manage_templates(cmd, args, socket, explicit_socket);
    }
    if (cmd == "config") {
        return config_command(args);
    }
    if (cmd == "models" && args.size() == 1 && std::string_view(args.front()) == "fetch") {
        execl(FACEID_MODEL_FETCH_PATH, FACEID_MODEL_FETCH_PATH, static_cast<char*>(nullptr));
        throw std::runtime_error("could not run the installed model fetcher");
    }
    usage();
    return 2;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        const std::span args(argv, static_cast<std::size_t>(argc));
        return run(args.subspan(1));
    } catch (const std::exception& error) {
        std::cerr << "faceid: " << error.what() << '\n';
        return 1;
    }
}

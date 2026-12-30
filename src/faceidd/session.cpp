#include "session.hpp"

#include <pwd.h>
#include <systemd/sd-login.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <fstream>
#include <memory>
#include <utility>

#include "faceid/camera.hpp"
#include "sleep_guard.hpp"

namespace faceid {
namespace {

using namespace std::chrono_literals;
using proto::AuthResult;

constexpr auto kFailureWindow = 60s;
constexpr auto kRequestTimeout = 1s;
constexpr auto kReplyTimeout = 500ms;
constexpr auto kEnrollTimeout = 60s;
constexpr std::size_t kSamplesPerPose = 4;
constexpr std::array<std::string_view, 5> kPoses{"center", "slight_left", "slight_right",
                                                 "slight_up", "slight_down"};

proto::Message error(std::string code) {
    return {.verb = FACEID_VERB_ERR, .fields = {{"code", std::move(code)}}};
}

proto::Message ok() { return {.verb = FACEID_VERB_OK, .fields = {}}; }

std::string field(const proto::Message& message, const std::string& key) {
    const auto iterator = message.fields.find(key);
    return iterator == message.fields.end() ? std::string{} : iterator->second;
}

std::optional<store::StoreError> store_error(const store::LoadResult& result) {
    if (const auto* issue = std::get_if<store::StoreError>(&result)) {
        return *issue;
    }
    return std::nullopt;
}

proto::Message explain_store_error(store::StoreError issue) {
    switch (issue) {
        case store::StoreError::NotEnrolled:
            return error("not_enrolled");
        case store::StoreError::ModelMismatch:
            return error("model_mismatch");
        case store::StoreError::Corrupt:
            return error("template_corrupt");
        case store::StoreError::Io:
            return error("template_io");
    }
    return error("template_io");
}

std::optional<uid_t> account_uid(const std::string& name) {
    passwd entry{};
    passwd* result = nullptr;
    std::array<char, 16384> buffer{};
    if (getpwnam_r(name.c_str(), &entry, buffer.data(), buffer.size(), &result) != 0 ||
        result == nullptr) {
        return std::nullopt;
    }
    return entry.pw_uid;
}

using LoginString = std::unique_ptr<char, decltype(&std::free)>;

// The PAM helper belongs to the system service until login succeeds. Only
// accept its requests while the local seat is showing SDDM's own greeter.
LoginString sddm_session(pid_t pid) {
    char* raw_unit = nullptr;
    if (sd_pid_get_unit(pid, &raw_unit) < 0) {
        return {nullptr, std::free};
    }
    const LoginString unit(raw_unit, std::free);
    char* raw_session = nullptr;
    uid_t owner{};
    if (std::string_view(unit.get()) != "sddm.service" ||
        sd_seat_get_active("seat0", &raw_session, &owner) < 0) {
        return {nullptr, std::free};
    }
    LoginString session(raw_session, std::free);
    char* raw_class = nullptr;
    if (account_uid("sddm") != owner || sd_session_get_class(session.get(), &raw_class) < 0) {
        return {nullptr, std::free};
    }
    const LoginString session_class(raw_class, std::free);
    if (std::string_view(session_class.get()) != "greeter") {
        return {nullptr, std::free};
    }
    return session;
}

// Plasma 6.8 runs the PAM worker under KWin's user unit, outside the login scope.
LoginString kde_session(pid_t pid, uid_t target) {
    uid_t owner{};
    char* raw_unit = nullptr;
    if (sd_pid_get_owner_uid(pid, &owner) < 0 || owner != target ||
        sd_pid_get_user_unit(pid, &raw_unit) < 0) {
        return {nullptr, std::free};
    }
    const LoginString unit(raw_unit, std::free);
    std::error_code error;
    char* display = nullptr;
    if (std::string_view(unit.get()) != "plasma-kwin_wayland.service" ||
        !std::filesystem::equivalent(std::format("/proc/{}/exe", pid),
                                     "/usr/lib/kscreenlocker_worker", error) ||
        sd_uid_get_display(owner, &display) < 0) {
        return {nullptr, std::free};
    }
    return {display, std::free};
}

LoginString caller_session(pid_t pid, std::string_view service, uid_t target) {
    if (service == "kde-face") {
        return kde_session(pid, target);
    }
    if (service == "sddm") {
        return sddm_session(pid);
    }
    char* raw_session = nullptr;
    const int status = sd_pid_get_session(pid, &raw_session);
    if (status == -ENODATA && service == "faceid-test") {
        // Desktop terminals can run in user units outside the login scope. Only the
        // isolated test may use the owner's display as a proxy for the caller's session.
        uid_t owner{};
        if (sd_pid_get_owner_uid(pid, &owner) < 0 || owner != target ||
            sd_uid_get_display(owner, &raw_session) < 0) {
            return {nullptr, std::free};
        }
    } else if (status < 0) {
        return {nullptr, std::free};
    }
    return {raw_session, std::free};
}

bool local_session(pid_t pid, std::string_view service, uid_t target) {
    const auto session = caller_session(pid, service, target);
    char* raw_seat = nullptr;
    if (!session || sd_session_get_seat(session.get(), &raw_seat) < 0) {
        return false;
    }
    const LoginString seat(raw_seat, std::free);
    char* raw_type = nullptr;
    if (sd_session_get_type(session.get(), &raw_type) < 0) {
        return false;
    }
    const LoginString type(raw_type, std::free);
    const std::string_view session_type(type.get());
    return seat && (session_type == "wayland" || session_type == "x11") &&
           sd_session_is_remote(session.get()) == 0 && sd_session_is_active(session.get()) > 0;
}

bool lid_open() {
    std::error_code issue;
    const std::filesystem::path path("/proc/acpi/button/lid");
    auto entries = std::filesystem::directory_iterator(path, issue);
    if (issue == std::errc::no_such_file_or_directory) {
        return true;
    }
    if (issue) {
        return false;
    }
    for (; entries != std::filesystem::directory_iterator{}; entries.increment(issue)) {
        std::ifstream state(entries->path() / "state");
        std::string line;
        if (!std::getline(state, line) || line.find("open") == std::string::npos) {
            return false;
        }
    }
    return !issue;
}

// Compare the central portion of the detected face on adjacent emitter states.
// These measurements are camera-specific and require genuine and spoof calibration.
Liveness emitter_signal(const Frame& lit, const Frame& unlit, const Detection& face,
                        const EmitterLimits& limits) {
    if (lit.width != unlit.width || lit.height != unlit.height || lit.timestamp < unlit.timestamp ||
        lit.timestamp - unlit.timestamp > 150ms) {
        return Liveness::Unavailable;
    }
    const auto clip = [](float position, int extent) {
        return static_cast<int>(std::clamp(position, 0.0F, static_cast<float>(extent)));
    };
    const auto& box = face.bbox;
    const int left = clip(box[0] + 0.15F * box[2], lit.width);
    const int right = clip(box[0] + 0.85F * box[2], lit.width);
    const int top = clip(box[1] + 0.15F * box[3], lit.height);
    const int bottom = clip(box[1] + 0.85F * box[3], lit.height);
    if (left >= right || top >= bottom) {
        return Liveness::Unavailable;
    }
    double sum = 0.0;
    double sum_squared = 0.0;
    const auto width = static_cast<std::size_t>(lit.width);
    for (int row = top; row < bottom; ++row) {
        const auto offset = static_cast<std::size_t>(row) * width;
        for (int col = left; col < right; ++col) {
            const auto index = offset + static_cast<std::size_t>(col);
            const auto difference = static_cast<double>(lit.pixels.at(index)) -
                                    static_cast<double>(unlit.pixels.at(index));
            sum += difference;
            sum_squared += difference * difference;
        }
    }
    const auto count = static_cast<double>(right - left) * static_cast<double>(bottom - top);
    const double mean = sum / count;
    const double deviation = std::sqrt(std::max(0.0, sum_squared / count - mean * mean));
    if (mean >= limits.min_mean_delta && deviation >= limits.min_spatial_deviation) {
        return Liveness::Live;
    }
    return Liveness::Unavailable;
}

float best_template_score(const Embedding& embedding, const store::Templates& templates) {
    float best = -1.0F;
    for (const auto& label : templates) {
        if (const auto similarity = best_match(embedding, label.samples)) {
            best = std::max(best, *similarity);
        }
    }
    return best;
}

struct AttemptResult {
    AuthResult result;
    std::optional<float> score;
};

AttemptResult capture_attempt(const DaemonConfig& config, Pipeline& pipeline,
                              const store::Templates& templates, ipc::Deadline deadline,
                              bool diagnose, SleepGuard* guard = nullptr) {
    std::optional<float> best_score;
    std::optional<Frame> unlit;
    Decision decision(config.match, deadline);
    try {
        const auto camera = open_v4l2_ir_camera(config.ir_device);
        while (ipc::Clock::now() < deadline) {
            if (guard && !guard->awake(false)) {
                return {.result = AuthResult::Error, .score = std::nullopt};
            }
            Frame frame = camera->next_frame();
            if (frame.illuminated == false) {
                unlit = std::move(frame);
                continue;
            }
            auto preceding_unlit = std::exchange(unlit, std::nullopt);
            if (frame.illuminated != true) {
                continue;
            }
            const auto result = pipeline.process(frame);
            if (const auto* face = std::get_if<FaceResult>(&result)) {
                const float score = best_template_score(face->embedding, templates);
                best_score = best_score ? std::max(*best_score, score) : score;
                const auto live =
                    preceding_unlit && config.emitter
                        ? emitter_signal(frame, *preceding_unlit, face->detection, *config.emitter)
                        : Liveness::Unavailable;
                if (!diagnose) {
                    if (const auto outcome =
                            decision.observe(frame.kind, true, score, live, ipc::Clock::now())) {
                        return {.result = *outcome, .score = best_score};
                    }
                }
            }
        }
    } catch (const CameraError&) {
        return {.result = AuthResult::CameraUnavailable, .score = best_score};
    }
    return {.result = diagnose ? (best_score ? AuthResult::NoMatch : AuthResult::NoFace)
                               : AuthResult::Timeout,
            .score = best_score};
}

}  // namespace

RequestHandler::RequestHandler(DaemonConfig config)
    : config_(std::move(config)),
      models_(load_vision_models(config_.model_directory)),
      store_(config_.template_directory, config_.key_file, models_.fingerprint) {}

void RequestHandler::handle(ipc::Connection& client, ipc::Peer peer, bool kde) {
    proto::Message response = error("bad_request");
    try {
        if (const auto request = client.read(ipc::Clock::now() + kRequestTimeout)) {
            // The desktop endpoint never dispatches management or score-only requests.
            if (kde) {
                if (request->verb == FACEID_VERB_AUTH && field(*request, "service") == "kde-face") {
                    response = authenticate(*request, peer);
                } else {
                    response = error("auth_unavailable");
                }
            } else if (request->verb == FACEID_VERB_STATUS && request->fields.empty()) {
                response = ok();
                response.fields.emplace("authentication",
                                        config_.auth_enabled ? "enabled" : "disabled");
            } else if (request->verb == FACEID_VERB_AUTH &&
                       field(*request, "service") != "kde-face") {
                response = authenticate(*request, peer);
            } else {
                const auto user = field(*request, "user");
                const auto label = field(*request, "label");
                if (store::valid_account_name(user) && account_uid(user)) {
                    if (request->verb == FACEID_VERB_LIST && request->fields.size() == 1) {
                        response = list(user);
                    } else if (request->verb == FACEID_VERB_ENROLL && request->fields.size() == 2 &&
                               store::valid_label(label)) {
                        response = enroll(client, user, label);
                    } else if (request->verb == FACEID_VERB_REMOVE &&
                               (request->fields.size() == 1 ||
                                (request->fields.size() == 2 && store::valid_label(label)))) {
                        response = remove(user, label);
                    }
                }
            }
        }
    } catch (const std::exception&) {
        std::fputs("faceidd: request failed\n", stderr);
        response = error("internal");
    }
    static_cast<void>(client.send(response, ipc::Clock::now() + kReplyTimeout));
}

proto::Message RequestHandler::authenticate(const proto::Message& request, ipc::Peer peer) {
    const auto started = ipc::Clock::now();
    const auto user = field(request, "user");
    const auto service = field(request, "service");
    const auto timeout = field(request, "timeout_ms");
    const auto require_ir = field(request, "require_ir");
    unsigned int requested_ms = 0;
    const auto parsed =
        std::from_chars(timeout.data(), timeout.data() + timeout.size(), requested_ms);
    const auto target = store::valid_account_name(user) ? account_uid(user) : std::nullopt;
    if (request.fields.size() != 4 || !target || service.empty() || service.size() > 64 ||
        (require_ir != "0" && require_ir != "1") || parsed.ec != std::errc{} ||
        parsed.ptr != timeout.data() + timeout.size() || requested_ms < 250 ||
        requested_ms > 10000) {
        return error("bad_request");
    }
    if (service == "kde-face" && (peer.uid != *target || peer.uid == 0 || require_ir != "1")) {
        return error("auth_unavailable");
    }
    const bool diagnose = service == "faceid-diagnostic";
    const auto allowed = config_.services.find(service);
    if (!diagnose) {
        if (!config_.auth_enabled || allowed == config_.services.end() || !allowed->second) {
            std::fputs("faceidd: skipped authentication (disabled by configuration)\n", stderr);
            return error("auth_unavailable");
        }
        if (!local_session(peer.pid, service, *target)) {
            std::fputs("faceidd: skipped authentication (no active local graphical session)\n",
                       stderr);
            return error("auth_unavailable");
        }
        if (!lid_open()) {
            std::fputs("faceidd: skipped authentication (lid closed or unreadable)\n", stderr);
            return error("auth_unavailable");
        }
    }

    const bool lock_screen = service == "kde-face";
    std::optional<SleepGuard> guard;
    if (lock_screen && !guard.emplace().awake(true)) {
        std::fputs("faceidd: KDE unlock skipped (sleep pending or state unavailable)\n", stderr);
        return error("auth_unavailable");
    }

    AttemptResult outcome{.result = AuthResult::Error, .score = std::nullopt};
    auto templates = store_.load(user);
    if (const auto issue = store_error(templates)) {
        if (*issue != store::StoreError::NotEnrolled) {
            return explain_store_error(*issue);
        }
        outcome.result = AuthResult::NotEnrolled;
    } else if (diagnose) {
        outcome = capture_attempt(
            config_, *models_.pipeline, std::get<store::Templates>(templates),
            started + std::min(config_.timeout, std::chrono::milliseconds(requested_ms)), true);
    } else {
        auto& failures = failures_[user];
        while (!failures.empty() && started - failures.front() >= kFailureWindow) {
            failures.pop_front();
        }
        if (failures.size() >= config_.max_attempts) {
            return error("rate_limited");
        }
        outcome = capture_attempt(
            config_, *models_.pipeline, std::get<store::Templates>(templates),
            started + std::min(config_.timeout, std::chrono::milliseconds(requested_ms)), false,
            guard ? &*guard : nullptr);
        if (guard &&
            (!guard->awake(true) || !local_session(peer.pid, service, *target) || !lid_open())) {
            std::fputs("faceidd: KDE attempt cancelled (sleep, session or lid change)\n", stderr);
            return error("auth_unavailable");
        }
        if (outcome.result == AuthResult::Match) {
            failures_.erase(user);
        } else if (outcome.result != AuthResult::CameraUnavailable) {
            failures.push_back(ipc::Clock::now());
        }
    }
    const auto elapsed =
        std::chrono::duration_cast<std::chrono::milliseconds>(ipc::Clock::now() - started);
    auto response = ok();
    const auto result = proto::to_string(outcome.result);
    response.fields.emplace("result", result);
    response.fields.emplace("elapsed_ms", std::to_string(elapsed.count()));
    if (outcome.score && service != "kde-face") {
        response.fields.emplace("score", std::format("{:.4f}", *outcome.score));
    }
    std::fprintf(stderr, "faceidd: result=%.*s elapsed_ms=%lld\n", static_cast<int>(result.size()),
                 result.data(), static_cast<long long>(elapsed.count()));
    return response;
}

proto::Message RequestHandler::enroll(ipc::Connection& client, const std::string& user,
                                      const std::string& label) {
    auto loaded = store_.load(user);
    if (const auto issue = store_error(loaded); issue && *issue != store::StoreError::NotEnrolled) {
        return explain_store_error(*issue);
    }
    auto templates = std::holds_alternative<store::Templates>(loaded)
                         ? std::get<store::Templates>(std::move(loaded))
                         : store::Templates{};
    auto existing = std::ranges::find(templates, label, &store::Label::name);
    if (existing == templates.end() && templates.size() >= store::kMaxLabels) {
        return error("too_many_labels");
    }

    store::Label enrollment{.name = label, .samples = {}};
    const auto deadline = ipc::Clock::now() + kEnrollTimeout;
    std::size_t lit_frames = 0;
    std::size_t unlit_frames = 0;
    std::size_t unknown_strobe_frames = 0;
    std::size_t no_face_frames = 0;
    std::size_t quality_rejected_frames = 0;
    std::size_t low_score_frames = 0;
    auto log_enroll_exit = [&](const char* reason) {
        std::fprintf(stderr,
                     "faceidd: enroll %s (captured=%zu lit=%zu unlit=%zu unknown_strobe=%zu "
                     "no_face=%zu quality=%zu low_score=%zu)\n",
                     reason, enrollment.samples.size(), lit_frames, unlit_frames,
                     unknown_strobe_frames, no_face_frames, quality_rejected_frames,
                     low_score_frames);
    };
    try {
        const auto camera = open_v4l2_ir_camera(config_.ir_device);
        for (const auto pose : kPoses) {
            const proto::Message progress{
                .verb = FACEID_VERB_PROGRESS,
                .fields = {{"pose", std::string(pose)},
                           {"captured", std::to_string(enrollment.samples.size())}},
            };
            if (!client.send(progress, ipc::Clock::now() + kReplyTimeout)) {
                log_enroll_exit("cancelled");
                return error("cancelled");
            }
            auto next_sample = ipc::Clock::now() + 550ms;
            for (std::size_t count = 0; count < kSamplesPerPose;) {
                if (client.disconnected()) {
                    log_enroll_exit("cancelled");
                    return error("cancelled");
                }
                if (ipc::Clock::now() >= deadline) {
                    const char* code = lit_frames == 0 ? "no_strobe" : "enroll_timeout";
                    log_enroll_exit(code);
                    return error(code);
                }
                const auto frame = camera->next_frame();
                if (!frame.illuminated.has_value()) {
                    ++unknown_strobe_frames;
                    continue;
                }
                if (!*frame.illuminated) {
                    ++unlit_frames;
                    continue;
                }
                ++lit_frames;
                if (ipc::Clock::now() < next_sample) {
                    continue;
                }
                auto result = models_.pipeline->process(frame);
                if (auto* face = std::get_if<FaceResult>(&result)) {
                    if (face->detection.score >= 0.90F) {
                        enrollment.samples.push_back(std::move(face->embedding));
                        ++count;
                        next_sample = ipc::Clock::now() + 300ms;
                    } else {
                        ++low_score_frames;
                    }
                } else if (const auto* issue = std::get_if<QualityIssue>(&result)) {
                    if (*issue == QualityIssue::NoFace) {
                        ++no_face_frames;
                    } else {
                        ++quality_rejected_frames;
                    }
                }
            }
        }
    } catch (const CameraError&) {
        log_enroll_exit("camera_unavailable");
        return error("camera_unavailable");
    }
    if (existing == templates.end()) {
        templates.push_back(std::move(enrollment));
    } else {
        *existing = std::move(enrollment);
    }
    if (const auto issue = store_.save(user, templates)) {
        return explain_store_error(*issue);
    }
    return ok();
}

proto::Message RequestHandler::list(const std::string& user) const {
    const auto loaded = store_.load(user);
    if (const auto issue = store_error(loaded)) {
        return *issue == store::StoreError::NotEnrolled ? ok() : explain_store_error(*issue);
    }
    std::string labels;
    for (const auto& label : std::get<store::Templates>(loaded)) {
        if (!labels.empty()) {
            labels.push_back(',');
        }
        labels += label.name;
    }
    auto response = ok();
    response.fields.emplace("labels", std::move(labels));
    return response;
}

proto::Message RequestHandler::remove(const std::string& user, const std::string& label) const {
    if (label.empty()) {
        const auto issue = store_.remove(user);
        return issue ? explain_store_error(*issue) : ok();
    }
    auto loaded = store_.load(user);
    if (const auto issue = store_error(loaded)) {
        return explain_store_error(*issue);
    }
    auto& templates = std::get<store::Templates>(loaded);
    if (std::erase_if(templates, [&](const store::Label& entry) { return entry.name == label; }) ==
        0) {
        return error("label_not_found");
    }
    const auto issue = templates.empty() ? store_.remove(user) : store_.save(user, templates);
    return issue ? explain_store_error(*issue) : ok();
}

}  // namespace faceid

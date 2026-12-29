#include <gtest/gtest.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

#include "../../src/faceidd/sleep_guard.hpp"
#include "decision/decision.hpp"
#include "faceid/ipc.hpp"
#include "faceid/opencv_pipeline.hpp"
#include "faceid/store.hpp"

namespace {

using namespace std::chrono_literals;
using faceid::Liveness;
using faceid::StreamKind;
using faceid::proto::AuthResult;

TEST(KdeUnlock, RejectsMissingSleepStateOrSuspendDuringCapture) {
    EXPECT_TRUE(faceid::stayed_awake(2s, 2s + 5us));
    EXPECT_FALSE(faceid::stayed_awake(std::nullopt, 2s));
    EXPECT_FALSE(faceid::stayed_awake(2s, std::nullopt));
    EXPECT_FALSE(faceid::stayed_awake(2s, 13s));
    EXPECT_FALSE(faceid::stayed_awake(2s, 2s + 10ms));
}

class TempDirectory {
public:
    TempDirectory() {
        std::array<char, 28> pattern{"/tmp/faceid-tests.XXXXXX"};
        const char* result = mkdtemp(pattern.data());
        if (result == nullptr) {
            throw std::runtime_error("mkdtemp failed");
        }
        path = result;
    }

    ~TempDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }

    TempDirectory(const TempDirectory&) = delete;
    TempDirectory& operator=(const TempDirectory&) = delete;
    TempDirectory(TempDirectory&&) = delete;
    TempDirectory& operator=(TempDirectory&&) = delete;

    std::filesystem::path path;
};

TEST(Decision, RequiresTwoLiveIrVotesAndRespectsDeadline) {
    const auto start = faceid::Decision::Clock::now();
    faceid::Decision decision({.threshold = 0.70F, .required = 2, .window = 3}, start + 100ms);
    EXPECT_FALSE(decision.observe(StreamKind::Rgb, true, 0.99F, Liveness::Live, start));
    EXPECT_FALSE(decision.observe(StreamKind::Ir, false, 0.99F, Liveness::Live, start));
    EXPECT_FALSE(decision.observe(StreamKind::Ir, true, 0.99F, Liveness::Unavailable, start));
    EXPECT_FALSE(decision.observe(StreamKind::Ir, true, 0.99F, Liveness::Live, start));
    EXPECT_EQ(decision.observe(StreamKind::Ir, true, 0.99F, Liveness::Live, start + 100ms),
              AuthResult::Timeout);
}

TEST(Decision, MatchVotesExpireAndSpoofTerminates) {
    const auto start = faceid::Decision::Clock::now();
    const faceid::MatchPolicy policy{.threshold = 0.70F, .required = 2, .window = 3};
    faceid::Decision decision(policy, start + 100ms);
    EXPECT_FALSE(decision.observe(StreamKind::Ir, true, 0.99F, Liveness::Live, start));
    for (int i = 0; i < 3; ++i) {
        EXPECT_FALSE(decision.observe(StreamKind::Ir, true, 0.60F, Liveness::Live, start));
    }
    EXPECT_FALSE(decision.observe(StreamKind::Ir, true, 0.99F, Liveness::Live, start));
    EXPECT_EQ(decision.observe(StreamKind::Ir, true, 0.99F, Liveness::Live, start),
              AuthResult::Match);

    faceid::Decision spoof(policy, start + 100ms);
    EXPECT_FALSE(spoof.observe(StreamKind::Ir, true, 0.99F, Liveness::Live, start));
    EXPECT_EQ(spoof.observe(StreamKind::Ir, true, 0.99F, Liveness::Spoof, start),
              AuthResult::SpoofSuspected);
    EXPECT_EQ(spoof.observe(StreamKind::Ir, true, 0.99F, Liveness::Live, start),
              AuthResult::SpoofSuspected);
}

TEST(Ipc, ReadsMultipleLinesAndReportsPeer) {
    std::array<int, 2> ends{};
    ASSERT_EQ(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends.data()), 0);
    faceid::ipc::Connection first(ends[0]);
    faceid::ipc::Connection second(ends[1]);
    const auto deadline = faceid::ipc::Clock::now() + 1s;
    const auto peer = first.peer();
    ASSERT_TRUE(peer);
    EXPECT_EQ(peer->uid, getuid());
    const faceid::proto::Message progress{.verb = FACEID_VERB_PROGRESS,
                                          .fields = {{"pose", "center"}}};
    const faceid::proto::Message ok{.verb = FACEID_VERB_OK, .fields = {}};
    ASSERT_TRUE(first.send(progress, deadline));
    ASSERT_TRUE(first.send(ok, deadline));
    EXPECT_EQ(second.read(deadline), progress);
    EXPECT_EQ(second.read(deadline), ok);
}

TEST(Store, PreservesPrivateTemplatesAndBindsThemToAccountAndModels) {
    const TempDirectory temp;
    const auto key = temp.path / "key";
    const auto data = temp.path / "templates";
    ASSERT_EQ(mkdir(data.c_str(), 0700), 0);
    faceid::store::TemplateStore::initialize_key(key);
    EXPECT_THROW(faceid::store::TemplateStore::initialize_key(key), std::runtime_error);

    faceid::ModelFingerprint model{};
    const faceid::store::TemplateStore store(data, key, model);
    EXPECT_EQ(std::get<faceid::store::StoreError>(store.load("alice")),
              faceid::store::StoreError::NotEnrolled);
    std::array<float, faceid::kSFaceDimensions> features{};
    features[0] = 1.0F;
    const faceid::store::Templates enrollment{
        {.name = "default", .samples = {faceid::Embedding(features)}}};
    ASSERT_EQ(store.save("alice", enrollment), std::nullopt);
    const auto result = store.load("alice");
    ASSERT_TRUE(std::holds_alternative<faceid::store::Templates>(result));
    const auto& loaded = std::get<faceid::store::Templates>(result);
    ASSERT_EQ(loaded.size(), 1);
    EXPECT_EQ(loaded.front().name, "default");
    ASSERT_EQ(loaded.front().samples.size(), 1);
    EXPECT_EQ(loaded.front().samples.front().cosine(enrollment.front().samples.front()), 1.0F);
    EXPECT_TRUE(store.save("../alice", enrollment).has_value());

    struct stat info{};
    ASSERT_EQ(stat((data / "alice.tpl").c_str(), &info), 0);
    EXPECT_EQ(info.st_mode & 0777U, 0600U);
    std::filesystem::copy_file(data / "alice.tpl", data / "bob.tpl");
    EXPECT_EQ(std::get<faceid::store::StoreError>(store.load("bob")),
              faceid::store::StoreError::Corrupt);

    model[0] = 1;
    const faceid::store::TemplateStore changed_model(data, key, model);
    EXPECT_EQ(std::get<faceid::store::StoreError>(changed_model.load("alice")),
              faceid::store::StoreError::ModelMismatch);
    std::fstream encrypted(data / "alice.tpl", std::ios::in | std::ios::out | std::ios::binary);
    ASSERT_TRUE(encrypted.seekg(-1, std::ios::end));
    char byte = 0;
    ASSERT_TRUE(encrypted.get(byte));
    ASSERT_TRUE(encrypted.seekp(-1, std::ios::end));
    ASSERT_TRUE(encrypted.put(static_cast<char>(static_cast<unsigned char>(byte) ^ 1U)));
    encrypted.close();
    EXPECT_EQ(std::get<faceid::store::StoreError>(store.load("alice")),
              faceid::store::StoreError::Corrupt);
    EXPECT_EQ(store.remove("alice"), std::nullopt);
    EXPECT_EQ(std::get<faceid::store::StoreError>(store.load("alice")),
              faceid::store::StoreError::NotEnrolled);
}

TEST(Vision, LoadsVerifiedLocalModelsAndRejectsEmptyScenes) {
    const std::filesystem::path path(FACEID_TEST_MODEL_DIR);
    if (!std::filesystem::is_regular_file(path / "face_detection_yunet_2023mar.onnx") ||
        !std::filesystem::is_regular_file(path / "face_recognition_sface_2021dec.onnx")) {
        GTEST_SKIP() << "Local model files are unavailable";
    }
    auto models = faceid::load_vision_models(path);
    const faceid::Frame dark{.kind = StreamKind::Ir,
                             .format = faceid::PixelFormat::Gray8,
                             .width = 320,
                             .height = 320,
                             .pixels = std::vector<std::uint8_t>(320U * 320U, 0),
                             .timestamp = {},
                             .illuminated = false};
    EXPECT_EQ(std::get<faceid::QualityIssue>(models.pipeline->process(dark)),
              faceid::QualityIssue::TooDark);
    auto blank = dark;
    std::ranges::fill(blank.pixels, std::uint8_t{32});
    blank.illuminated = true;
    EXPECT_EQ(std::get<faceid::QualityIssue>(models.pipeline->process(blank)),
              faceid::QualityIssue::NoFace);
}

}  // namespace

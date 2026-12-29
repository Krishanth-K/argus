#include "faceid/opencv_pipeline.hpp"

#include <sodium.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/objdetect/face.hpp>
#include <span>
#include <stdexcept>
#include <vector>

namespace faceid {
namespace {

constexpr int kMinFacePixels = 80;
constexpr float kDetectionThreshold = 0.8F;
constexpr double kMinLaplacianVariance = 10.0;
constexpr std::streamoff kMaxModelSize = 64 * 1024 * 1024;

std::vector<unsigned char> read_model(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (size <= 0 || size > kMaxModelSize) {
        throw std::runtime_error("cannot read model: " + path.string());
    }
    std::vector<unsigned char> bytes(static_cast<std::size_t>(size));
    input.seekg(0);
    if (!input.read(reinterpret_cast<char*>(bytes.data()), size)) {
        throw std::runtime_error("cannot read model: " + path.string());
    }
    return bytes;
}

bool pose_is_usable(const Detection& face) {
    const auto point = [&](std::size_t index) {
        return cv::Point2f(face.landmarks.at(index)[0], face.landmarks.at(index)[1]);
    };
    const auto eyes = (point(0) + point(1)) * 0.5F;
    const auto mouth = (point(3) + point(4)) * 0.5F;
    const auto eye_line = point(1) - point(0);
    const float eye_distance = std::hypot(eye_line.x, eye_line.y);
    if (eye_distance < 1.0F || std::abs(eye_line.y) > eye_distance * 0.5F) {
        return false;
    }
    const auto axis = eye_line * (1.0F / eye_distance);
    const auto down = cv::Point2f(-axis.y, axis.x);
    const float face_height = (mouth - eyes).dot(down);
    if (std::abs(face_height) < 1.0F) {
        return false;
    }
    const auto nose = point(2) - eyes;
    const float yaw = nose.dot(axis) / eye_distance;
    const float pitch = nose.dot(down) / face_height;
    // Landmark ratios provide a coarse quality gate for extreme poses.
    return std::abs(yaw) <= 0.32F && pitch >= 0.20F && pitch <= 0.85F;
}

class OpenCvPipeline final : public Pipeline {
public:
    OpenCvPipeline(const std::vector<unsigned char>& detector,
                   const std::vector<unsigned char>& recognizer)
        : detector_(cv::FaceDetectorYN::create("onnx", detector, {}, {320, 320},
                                               kDetectionThreshold, 0.3F, 50)),
          recognizer_(cv::FaceRecognizerSF::create("onnx", recognizer, {})) {}

    FrameResult process(const Frame& frame) override {
        const bool is_gray = frame.format == PixelFormat::Gray8;
        const std::size_t channels = is_gray ? 1U : 3U;
        if (frame.width < 16 || frame.height < 16 || frame.width > 8192 || frame.height > 8192 ||
            frame.pixels.size() != static_cast<std::size_t>(frame.width) *
                                       static_cast<std::size_t>(frame.height) * channels) {
            throw std::invalid_argument("invalid camera frame");
        }

        // OpenCV accepts a writable pointer for a Mat view. These operations only read the view.
        cv::Mat view(frame.height, frame.width, is_gray ? CV_8UC1 : CV_8UC3,
                     const_cast<std::uint8_t*>(frame.pixels.data()));
        cv::Mat gray;
        cv::Mat bgr;
        if (is_gray) {
            gray = view;
            cv::cvtColor(view, bgr, cv::COLOR_GRAY2BGR);
        } else {
            bgr = view;
            cv::cvtColor(view, gray, cv::COLOR_BGR2GRAY);
        }
        if (cv::mean(gray)[0] < 2.0) {
            return QualityIssue::TooDark;
        }

        detector_->setInputSize(bgr.size());
        cv::Mat faces;
        detector_->detect(bgr, faces);
        if (faces.empty()) {
            return QualityIssue::NoFace;
        }
        if (faces.type() != CV_32FC1 || faces.cols != 15) {
            throw std::runtime_error("unexpected YuNet output");
        }

        int best = -1;
        float largest_area = 0.0F;
        for (int row = 0; row < faces.rows; ++row) {
            const std::span values(faces.ptr<float>(row), 15);
            const float area = values[2] * values[3];
            if (std::ranges::all_of(values, [](float value) { return std::isfinite(value); }) &&
                values[2] > 0.0F && values[3] > 0.0F && std::isfinite(area) &&
                area > largest_area) {
                best = row;
                largest_area = area;
            }
        }
        if (best < 0) {
            return QualityIssue::NoFace;
        }

        const std::span values(faces.ptr<float>(best), 15);
        Detection detection;
        std::ranges::copy(values.first<4>(), detection.bbox.begin());
        for (std::size_t index = 0; index < detection.landmarks.size(); ++index) {
            detection.landmarks.at(index) = {values[4 + index * 2], values[5 + index * 2]};
        }
        detection.score = values[14];

        const auto clip = [](float coordinate, int limit) {
            return static_cast<int>(std::clamp(coordinate, 0.0F, static_cast<float>(limit)));
        };
        const cv::Point top_left(clip(values[0], frame.width), clip(values[1], frame.height));
        const cv::Point bottom_right(clip(values[0] + values[2], frame.width),
                                     clip(values[1] + values[3], frame.height));
        const cv::Rect face_box(top_left, bottom_right);
        if (std::min(face_box.width, face_box.height) < kMinFacePixels) {
            return QualityIssue::TooSmall;
        }
        if (!pose_is_usable(detection)) {
            return QualityIssue::BadPose;
        }

        const auto face_gray = gray(face_box);
        const double brightness = cv::mean(face_gray)[0];
        if (brightness < 5.0) {
            return QualityIssue::TooDark;
        }
        if (brightness > 245.0) {
            return QualityIssue::TooBright;
        }
        cv::Mat laplacian;
        cv::Scalar mean;
        cv::Scalar deviation;
        cv::Laplacian(face_gray, laplacian, CV_32F);
        cv::meanStdDev(laplacian, mean, deviation);
        if (deviation[0] * deviation[0] < kMinLaplacianVariance) {
            return QualityIssue::Blurry;
        }

        cv::Mat aligned;
        cv::Mat features;
        recognizer_->alignCrop(bgr, faces.row(best), aligned);
        recognizer_->feature(aligned, features);
        if (features.type() != CV_32FC1 || !features.isContinuous() ||
            features.total() != kSFaceDimensions) {
            throw std::runtime_error("unexpected SFace output");
        }
        const std::span embedding(features.ptr<float>(), kSFaceDimensions);
        const auto norm = cv::norm(features);
        if (!std::isfinite(norm) || norm <= 0.0 || norm > 1e15) {
            throw std::runtime_error("invalid SFace embedding");
        }
        return FaceResult{.detection = detection, .embedding = Embedding(embedding)};
    }

private:
    cv::Ptr<cv::FaceDetectorYN> detector_;
    cv::Ptr<cv::FaceRecognizerSF> recognizer_;
};

}  // namespace

VisionModels load_vision_models(const std::filesystem::path& model_directory) {
    const auto detector = read_model(model_directory / "face_detection_yunet_2023mar.onnx");
    const auto recognizer = read_model(model_directory / "face_recognition_sface_2021dec.onnx");
    std::array<unsigned char, 2 * crypto_hash_sha256_BYTES> digests{};
    ModelFingerprint fingerprint{};
    if (crypto_hash_sha256(digests.data(), detector.data(), detector.size()) != 0 ||
        crypto_hash_sha256(std::span(digests).last<crypto_hash_sha256_BYTES>().data(),
                           recognizer.data(), recognizer.size()) != 0 ||
        crypto_hash_sha256(fingerprint.data(), digests.data(), digests.size()) != 0) {
        throw std::runtime_error("cannot fingerprint vision models");
    }
    return {.pipeline = std::make_unique<OpenCvPipeline>(detector, recognizer),
            .fingerprint = fingerprint};
}

}  // namespace faceid

# Models

Weights are **never committed**. To download them and verify the checksums:

```sh
models/fetch.sh
```

In use (licenses checked):
- **Detector:** YuNet, `face_detection_yunet_2023mar.onnx` (OpenCV Zoo, MIT), via `cv2.FaceDetectorYN`. It finds the face box and 5 landmarks.
- **Embedder:** SFace, `face_recognition_sface_2021dec.onnx` (OpenCV Zoo, Apache-2.0), via `cv2.FaceRecognizerSF`. It turns an aligned 112x112 face into a 128-d vector.

Candidates for later (PLAN §7.2–7.3):
- Anti-spoof: MiniFASNet (Silent-Face-Anti-Spoofing, Apache-2.0), via `cv::dnn`.
- Alternative embedders: EdgeFace, MobileFaceNet. InsightFace ArcFace weights are non-commercial only.

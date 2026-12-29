"""Shared helpers for the Phase 1 prototype scripts.

Throwaway code: the findings matter, not this file. Same models as the C++
code will use later (YuNet + SFace through OpenCV), so the numbers carry over.
"""

from __future__ import annotations

import os
import pathlib

# The pip OpenCV wheel bundles Qt with only the X11 ("xcb") plugin, no Wayland one.
# On a Wayland desktop, open the windows through XWayland instead of crashing.
# Qt reads this when the first window opens, so setting it here is early enough.
if os.environ.get("QT_QPA_PLATFORM", "").startswith("wayland"):
    os.environ["QT_QPA_PLATFORM"] = "xcb"

import cv2
import numpy as np

ROOT = pathlib.Path(__file__).resolve().parents[2]
MODELS = ROOT / "models"
DATA = ROOT / "prototype" / "data"          # git-ignored: embeddings live here
CAPTURES = ROOT / "prototype" / "captures"  # git-ignored: saved frames live here

YUNET = MODELS / "face_detection_yunet_2023mar.onnx"
SFACE = MODELS / "face_recognition_sface_2021dec.onnx"

# My laptop's cameras (docs/hardware.md).
DEFAULT_DEVICES = {"rgb": "/dev/video0", "ir": "/dev/video2"}

# SFace's published cosine threshold (on RGB). Only a starting point:
# calibrating my own thresholds, separately for RGB and IR, is the goal of Phase 1.
SFACE_COSINE_THRESHOLD = 0.363

# OpenCV 5 prints a harmless "Targets are not supported" warning per model; hide it.
cv2.utils.logging.setLogLevel(cv2.utils.logging.LOG_LEVEL_ERROR)


def open_camera(device: str, kind: str) -> cv2.VideoCapture:
    """Open a V4L2 camera. RGB is asked for MJPG at 640x480; IR uses its native GREY format."""
    cap = cv2.VideoCapture(device, cv2.CAP_V4L2)
    if not cap.isOpened():
        raise SystemExit(f"could not open {device} (busy, missing, or no permission?)")
    if kind == "rgb":
        cap.set(cv2.CAP_PROP_FOURCC, cv2.VideoWriter_fourcc(*"MJPG"))
        cap.set(cv2.CAP_PROP_FRAME_WIDTH, 640)
        cap.set(cv2.CAP_PROP_FRAME_HEIGHT, 480)
    return cap


# IR frames from my strobing emitter: lit ones average about 25-32, unlit ones about 0.
UNLIT_MEAN = 2.0


def is_unlit(bgr: np.ndarray) -> bool:
    """True for the black in-between frames of a strobing IR emitter (docs/hardware.md)."""
    return float(bgr[:, :, 0].mean()) < UNLIT_MEAN


def read_bgr(cap: cv2.VideoCapture) -> np.ndarray | None:
    """Read one frame as 3-channel BGR. OpenCV expands GREY (IR) frames to BGR by itself;
    if a backend hands back a 2-D greyscale frame, expand it here."""
    ok, frame = cap.read()
    if not ok or frame is None:
        return None
    if frame.ndim == 2:
        frame = cv2.cvtColor(frame, cv2.COLOR_GRAY2BGR)
    return frame


class FaceModels:
    """YuNet (detect) + SFace (align + embed)."""

    def __init__(self, detect_score: float = 0.8) -> None:
        for path in (YUNET, SFACE):
            if not path.exists():
                raise SystemExit(f"missing {path.name}: run models/fetch.sh first")
        # Input size is a placeholder; detect() sets the real one per frame.
        self.detector = cv2.FaceDetectorYN.create(str(YUNET), "", (320, 320), detect_score, 0.3, 50)
        self.recognizer = cv2.FaceRecognizerSF.create(str(SFACE), "")

    def detect(self, bgr: np.ndarray) -> np.ndarray:
        """All faces in the frame, as rows of 15 floats:
        x, y, w, h, then 5 landmarks (right eye, left eye, nose tip, right and
        left mouth corner) as x/y pairs, then the detector's confidence."""
        h, w = bgr.shape[:2]
        self.detector.setInputSize((w, h))
        _, faces = self.detector.detect(bgr)
        return faces if faces is not None else np.empty((0, 15), np.float32)

    def embed(self, bgr: np.ndarray, face: np.ndarray) -> np.ndarray:
        """Align the face upright from its landmarks (a 112x112 crop), then turn it
        into a 128-number vector, L2-normalised so a dot product is the cosine."""
        crop = self.recognizer.alignCrop(bgr, face)
        feat = self.recognizer.feature(crop).flatten().astype(np.float32)
        return feat / np.linalg.norm(feat)


def largest_face(faces: np.ndarray) -> np.ndarray | None:
    if len(faces) == 0:
        return None
    return faces[np.argmax(faces[:, 2] * faces[:, 3])]


def best_cosine(probe: np.ndarray, templates: np.ndarray) -> float:
    """Highest cosine similarity between one embedding and any enrolled one."""
    return float(np.max(templates @ probe))


def draw_face(img: np.ndarray, face: np.ndarray, color: tuple[int, int, int], label: str = "") -> None:
    x, y, w, h = face[:4].astype(int)
    cv2.rectangle(img, (x, y), (x + w, y + h), color, 2)
    for i in range(5):
        cx, cy = face[4 + 2 * i : 6 + 2 * i].astype(int)
        cv2.circle(img, (cx, cy), 2, color, -1)
    if label:
        cv2.putText(img, label, (x, max(y - 8, 14)), cv2.FONT_HERSHEY_SIMPLEX, 0.55, color, 2)


def put_lines(img: np.ndarray, lines: list[str], color: tuple[int, int, int] = (255, 255, 255)) -> None:
    """Text overlay in the top-left corner, with a dark outline so it reads on any image."""
    for i, line in enumerate(lines):
        org = (8, 20 + 20 * i)
        cv2.putText(img, line, org, cv2.FONT_HERSHEY_SIMPLEX, 0.5, (0, 0, 0), 3)
        cv2.putText(img, line, org, cv2.FONT_HERSHEY_SIMPLEX, 0.5, color, 1)

"""Phase 1, step 2: enroll my face, then watch the match score live.

enroll: captures good face frames while I slowly move my head, turns each into
        an embedding (128 numbers), and saves them to prototype/data/ (git-ignored).
        No images are saved.
verify: for every frame, finds the face, embeds it, and shows the best cosine
        similarity against my enrolled embeddings. Green = above threshold.
        On quit, prints the score range I saw: that's the data for choosing a threshold.

Things to try in verify (and note the scores):
  - me: centred, turned, far away, glasses on/off, dark room vs lit room
  - someone else, if they agree
  - a photo of me on my phone, and printed. Watch how IR and RGB react differently.

Usage:
  python scripts/face_demo.py enroll --camera ir
  python scripts/face_demo.py verify --camera ir
  python scripts/face_demo.py verify --camera rgb --threshold 0.4
Keys: q = quit
"""

from __future__ import annotations

import argparse
import json
import re
import time

import cv2
import numpy as np
from common import (
    DATA,
    DEFAULT_DEVICES,
    SFACE_COSINE_THRESHOLD,
    FaceModels,
    best_cosine,
    draw_face,
    is_unlit,
    largest_face,
    open_camera,
    put_lines,
    read_bgr,
)

MIN_FACE_PX = 80       # ignore faces smaller than this (too far away to trust)
ENROLL_MIN_SCORE = 0.9  # only enroll frames the detector is very sure about
ENROLL_EVERY = 4        # keep every Nth good frame, so the samples differ in pose
POSES = ("center", "slight left", "slight right", "slight up", "slight down")

GREEN, RED, YELLOW = (0, 200, 0), (0, 0, 230), (0, 220, 220)


def template_path(name: str, camera: str):
    return DATA / f"{name}_{camera}.npy"


def pose_is_usable(face: np.ndarray) -> bool:
    first_eye, second_eye, nose, first_mouth, second_mouth = face[4:14].reshape(5, 2)
    eyes = (first_eye + second_eye) * 0.5
    mouth = (first_mouth + second_mouth) * 0.5
    eye_line = second_eye - first_eye
    distance = float(np.linalg.norm(eye_line))
    if distance < 1.0 or abs(eye_line[1]) > distance * 0.5:
        return False
    axis = eye_line / distance
    down = np.array([-axis[1], axis[0]])
    height = float((mouth - eyes) @ down)
    if abs(height) < 1.0:
        return False
    yaw = float((nose - eyes) @ axis) / distance
    pitch = float((nose - eyes) @ down) / height
    return abs(yaw) <= 0.32 and 0.20 <= pitch <= 0.85


def emitter_signal(lit: np.ndarray, unlit: np.ndarray, face: np.ndarray) -> tuple[float | None, float | None]:
    x, y, width, height = map(float, face[:4])
    rows, cols = lit.shape[:2]
    left = int(np.clip(x + 0.15 * width, 0, cols))
    right = int(np.clip(x + 0.85 * width, 0, cols))
    top = int(np.clip(y + 0.15 * height, 0, rows))
    bottom = int(np.clip(y + 0.85 * height, 0, rows))
    if left >= right or top >= bottom:
        return None, None
    difference = (lit[top:bottom, left:right, 0].astype(np.float32)
                  - unlit[top:bottom, left:right, 0])
    return float(difference.mean()), float(difference.std())


def enroll(args, models: FaceModels, cap: cv2.VideoCapture) -> None:
    samples: list[np.ndarray] = []
    good = 0
    targets = np.cumsum([args.samples // len(POSES) + (i < args.samples % len(POSES))
                         for i in range(len(POSES))])
    pose_index = 0
    while len(samples) < args.samples:
        frame = read_bgr(cap)
        if frame is None:
            raise SystemExit("camera read failed")
        if args.camera == "ir" and is_unlit(frame):
            continue  # emitter's off-frame: nothing to see
        face = largest_face(models.detect(frame))
        view = frame.copy()
        status = "no face"
        if face is not None:
            big_enough = min(face[2], face[3]) >= MIN_FACE_PX
            confident = face[14] >= ENROLL_MIN_SCORE
            if big_enough and confident and pose_is_usable(face):
                good += 1
                if good % ENROLL_EVERY == 0:
                    samples.append(models.embed(frame, face))
                status = "good"
            else:
                status = "too small / unsure / extreme pose"
            draw_face(view, face, GREEN if status == "good" else YELLOW, f"{face[14]:.2f}")
        put_lines(view, [
            f"ENROLL {args.name} ({args.camera})  {len(samples)}/{args.samples}",
            f"look {POSES[pose_index]} and hold",
            f"face: {status}",
        ])
        cv2.imshow("faceid enroll (q quit)", view)
        if cv2.waitKey(1) & 0xFF == ord("q"):
            raise SystemExit("enroll cancelled, nothing saved")
        if len(samples) >= targets[pose_index]:
            pose_index += 1
            good = 0

    DATA.mkdir(parents=True, exist_ok=True)
    out = template_path(args.name, args.camera)
    np.save(out, np.stack(samples))
    print(f"saved {len(samples)} embeddings to {out} (git-ignored)")

    # How similar are my own samples to each other? This is roughly the
    # best case for "same person" scores.
    s = np.stack(samples)
    sims = s @ s.T
    off_diag = sims[~np.eye(len(s), dtype=bool)]
    print(f"self-similarity between samples: min {off_diag.min():.3f}, mean {off_diag.mean():.3f}")


def load_templates(args) -> np.ndarray:
    path = template_path(args.name, args.camera)
    if not path.exists():
        raise SystemExit(f"no templates at {path}: run enroll --camera {args.camera} first")
    templates = np.load(path)
    print(f"loaded {len(templates)} templates from {path}")
    return templates


def verify(args, models: FaceModels, cap: cv2.VideoCapture, templates: np.ndarray) -> None:
    scores: list[float] = []
    timings: list[float] = []
    records: list[dict[str, float | None]] = []
    previous_unlit = None
    skipped_pose = 0
    deadline = time.perf_counter() + args.seconds if args.seconds else float("inf")
    while time.perf_counter() < deadline and (args.frames is None or len(records) < args.frames):
        frame = read_bgr(cap)
        if frame is None:
            raise SystemExit("camera read failed")
        if args.camera == "ir" and is_unlit(frame):
            previous_unlit = (frame, time.perf_counter())
            if not args.headless and cv2.waitKey(1) & 0xFF == ord("q"):
                break
            continue
        unlit = previous_unlit
        previous_unlit = None
        t = time.perf_counter()
        face = largest_face(models.detect(frame))
        score = None
        mean_delta, deviation = None, None
        label = "too small"
        if face is not None and min(face[2], face[3]) >= MIN_FACE_PX and not pose_is_usable(face):
            skipped_pose += 1
            label = "extreme pose"
        elif face is not None and min(face[2], face[3]) >= MIN_FACE_PX:
            score = best_cosine(models.embed(frame, face), templates)
            if unlit is not None and t - unlit[1] <= 0.150 and unlit[0].shape == frame.shape:
                mean_delta, deviation = emitter_signal(frame, unlit[0], face)
        timings.append((time.perf_counter() - t) * 1000)
        if score is not None:
            scores.append(score)
        records.append({"cosine": score, "emitter_delta": mean_delta, "emitter_deviation": deviation})
        if args.headless:
            continue

        view = frame.copy()
        if face is not None:
            if score is None:
                draw_face(view, face, YELLOW, label)
            else:
                ok = score >= args.threshold
                draw_face(view, face, GREEN if ok else RED, f"{score:.3f} {'MATCH' if ok else 'no'}")
        put_lines(view, [
            f"VERIFY vs {args.name} ({args.camera})  threshold {args.threshold:.3f}",
            f"detect+embed {np.mean(timings[-30:]):5.1f} ms",
            f"score {score:.3f}" if score is not None else "score -",
        ])
        cv2.imshow("faceid verify (q quit)", view)
        if cv2.waitKey(1) & 0xFF == ord("q"):
            break

    if scores:
        s = np.array(scores)
        print(f"\n--- scores over {len(s)} frames ---")
        print(f"min {s.min():.3f}  p5 {np.percentile(s, 5):.3f}  mean {s.mean():.3f}  max {s.max():.3f}")
        print(f"frames at or above {args.threshold:.3f}: {np.mean(s >= args.threshold) * 100:.1f}%")
        print(f"detect+embed time: mean {np.mean(timings):.1f} ms")
        print("Note who/what was in front of the camera, and record it in docs/phase1-results.md.")
    print(f"usable score frames: {len(scores)}/{len(records)}; pose rejects: {skipped_pose}")
    if args.session:
        sessions = DATA / "sessions"
        sessions.mkdir(mode=0o700, parents=True, exist_ok=True)
        path = sessions / f"{args.session}.json"
        with path.open("x", encoding="utf-8") as output:
            json.dump({"truth": args.truth, "camera": args.camera, "frames": records}, output,
                      allow_nan=False)
        print(f"saved score-only session to {path}")


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("mode", choices=["enroll", "verify"])
    ap.add_argument("--camera", choices=["ir", "rgb"], default="ir")
    ap.add_argument("--device", help="override the device node (default from docs/hardware.md)")
    ap.add_argument("--name", default="me", help="whose templates to enroll or verify against")
    ap.add_argument("--samples", type=int, default=20, help="embeddings to collect when enrolling")
    ap.add_argument("--threshold", type=float, default=SFACE_COSINE_THRESHOLD)
    ap.add_argument("--frames", type=int, help="number of illuminated frames to verify")
    ap.add_argument("--seconds", type=float, help="maximum verification time in seconds")
    ap.add_argument("--headless", action="store_true", help="verify without a camera preview")
    ap.add_argument("--session", help="save a labelled, score-only verification session")
    ap.add_argument("--truth", choices=["genuine", "impostor", "print", "screen"])
    args = ap.parse_args()

    if not re.fullmatch(r"[\w-]{1,32}", args.name, re.ASCII):
        ap.error("invalid enrollment name")
    if args.mode == "enroll" and (args.headless or args.frames is not None or args.seconds is not None
                                  or args.session or args.truth):
        ap.error("headless capture and session recording are available in verify mode")
    if args.mode == "enroll" and args.samples < len(POSES):
        ap.error(f"enrollment needs at least {len(POSES)} samples")
    if args.frames is not None and args.frames <= 0:
        ap.error("--frames must be positive")
    if args.seconds is not None and not 0 < args.seconds <= 600:
        ap.error("--seconds must be positive and at most 600")
    if (args.headless or args.session) and args.seconds is None:
        args.seconds = 4.0
    if bool(args.session) != bool(args.truth) or (args.session and not
            re.fullmatch(r"[\w-]{1,64}", args.session, re.ASCII)):
        ap.error("--session needs a simple name and a --truth label")
    templates = load_templates(args) if args.mode == "verify" else None  # before opening the camera
    models = FaceModels()
    cap = open_camera(args.device or DEFAULT_DEVICES[args.camera], args.camera)
    try:
        if templates is None:
            enroll(args, models, cap)
        else:
            verify(args, models, cap, templates)
    finally:
        cap.release()
        if not args.headless:
            cv2.destroyAllWindows()


if __name__ == "__main__":
    main()

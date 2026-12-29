"""Historical prototype matcher. For offline experiments only.

Use the compiled module for PAM. A privileged PAM stack must never execute
a script, interpreter or templates controlled by the requesting account.
"""

from __future__ import annotations

import argparse
import collections
import os
import sys
import time

from common import (DATA, DEFAULT_DEVICES, FaceModels, best_cosine, is_unlit, largest_face,
                    open_camera, read_bgr)

import numpy as np

MIN_FACE_PX = 80


def say(msg: str) -> None:
    # With pam_exec's `stdout` option, this is shown in the terminal or at the prompt.
    print(f"faceid: {msg}", flush=True)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--user", required=True, help="the only account this check may unlock")
    ap.add_argument("--name", default="me", help="template name in prototype/data/")
    ap.add_argument("--threshold", type=float, default=0.70)  # provisional, docs/phase1-results.md
    ap.add_argument("--k", type=int, default=2, help="matching lit frames needed ...")
    ap.add_argument("--n", type=int, default=3, help="... among the last N evaluated")
    ap.add_argument("--timeout", type=float, default=4.0, help="seconds before giving up")
    args = ap.parse_args()

    # Every early exit happens before the camera opens.
    if os.environ.get("PAM_RHOST"):
        return 1  # remote session (e.g. SSH): never use the camera
    if os.environ.get("PAM_USER", args.user) != args.user:
        return 1  # never unlock some other account with my face
    path = DATA / f"{args.name}_ir.npy"
    if not path.exists():
        say(f"no templates at {path}")
        return 1
    templates = np.load(path)

    say("looking for your face...")
    models = FaceModels()
    cap = open_camera(DEFAULT_DEVICES["ir"], "ir")
    recent: collections.deque[bool] = collections.deque(maxlen=args.n)
    start = time.monotonic()
    best = 0.0
    try:
        while time.monotonic() - start < args.timeout:
            frame = read_bgr(cap)
            if frame is None:
                say("camera read failed")
                return 1
            if is_unlit(frame):
                continue  # the emitter's off-frame
            face = largest_face(models.detect(frame))
            if face is None or min(face[2], face[3]) < MIN_FACE_PX:
                continue  # no usable face in this frame: keep looking
            score = best_cosine(models.embed(frame, face), templates)
            best = max(best, score)
            recent.append(score >= args.threshold)
            if sum(recent) >= args.k:
                say(f"matched (score {score:.2f}, {time.monotonic() - start:.2f}s)")
                return 0
    finally:
        cap.release()
    say(f"no match (best {best:.2f}), falling back to password")
    return 1


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as e:  # any crash = no unlock, password still works
        say(f"error: {e}")
        sys.exit(1)

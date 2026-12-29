"""Phase 1, step 1: look at the cameras and find out what the IR emitter does.

Shows the IR (and RGB) feed with live brightness stats, then prints a verdict:
  - emitter strobing: frames alternate lit/unlit (best case: free liveness signal)
  - emitter steady on: IR image stays bright, even in a dark room
  - emitter off: IR image is dark, so it needs linux-enable-ir-emitter

Run it in a DARK room for the verdict to mean anything (sunlight contains IR).

Usage:
  python scripts/camera_probe.py               # IR + RGB side by side
  python scripts/camera_probe.py --no-rgb      # IR only
  python scripts/camera_probe.py --headless --frames 120   # no window, stats only
Keys: q = quit, s = save the current frames to prototype/captures/
"""

from __future__ import annotations

import argparse
import collections
import time

import cv2
import numpy as np

from common import CAPTURES, DEFAULT_DEVICES, open_camera, put_lines, read_bgr

# Two consecutive IR frames whose mean brightness differs by more than this
# (0-255 scale) count as one "lit vs unlit" flip.
FLIP_DELTA = 8.0
WINDOW = 30  # frames of history for the live stats


def strobe_ratio(means: collections.deque[float]) -> float:
    """Fraction of consecutive frame pairs that flip brightness up/down/up/down.
    Near 1.0 means the emitter fires on every other frame."""
    m = np.array(means)
    if len(m) < 4:
        return 0.0
    d = np.diff(m)
    big = np.abs(d) > FLIP_DELTA
    alternating = np.sign(d[1:]) != np.sign(d[:-1])
    return float(np.mean(big[1:] & big[:-1] & alternating))


def verdict(mean: float, strobe: float) -> str:
    if strobe > 0.7:
        return "emitter STROBING (lit/unlit frames alternate). Great: lit-minus-unlit is a liveness signal."
    if mean > 60:
        return ("IR image is BRIGHT: emitter probably on (steady). If you're not in a dark room, "
                "re-test in one: sunlight and lamps contain IR too.")
    return ("IR image is DARK: emitter probably OFF. Next: install linux-enable-ir-emitter (AUR), "
            "run `sudo linux-enable-ir-emitter configure`, then re-run this probe.")


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--ir", default=DEFAULT_DEVICES["ir"])
    ap.add_argument("--rgb", default=DEFAULT_DEVICES["rgb"])
    ap.add_argument("--no-rgb", action="store_true", help="only open the IR camera")
    ap.add_argument("--headless", action="store_true", help="no window, print stats only")
    ap.add_argument("--frames", type=int, default=0, help="stop after N IR frames (0 = until q)")
    args = ap.parse_args()

    ir = open_camera(args.ir, "ir")
    rgb = None
    if not args.no_rgb:
        try:
            rgb = open_camera(args.rgb, "rgb")
        except SystemExit as e:
            # Both sensors share one USB device; some cameras refuse two streams at once.
            print(f"RGB camera unavailable, continuing with IR only: {e}")

    means: collections.deque[float] = collections.deque(maxlen=WINDOW)
    all_means: list[float] = []
    t0 = time.monotonic()
    n = 0
    try:
        while args.frames == 0 or n < args.frames:
            frame = read_bgr(ir)
            if frame is None:
                print("IR read failed")
                break
            n += 1
            gray = frame[:, :, 0]
            mean = float(gray.mean())
            means.append(mean)
            all_means.append(mean)
            fps = n / max(time.monotonic() - t0, 1e-6)
            strobe = strobe_ratio(means)

            if args.headless:
                if n % 30 == 0:
                    print(f"frame {n:5d}  mean {mean:6.1f}  strobe {strobe:.2f}  fps {fps:5.1f}")
                continue

            view = frame.copy()
            put_lines(view, [
                f"IR {args.ir}  {frame.shape[1]}x{frame.shape[0]}  {fps:4.1f} fps",
                f"brightness {mean:6.1f}  (min {gray.min()}, max {gray.max()})",
                f"strobe ratio {strobe:.2f}  {'LIT' if len(means) > 1 and mean > np.mean(means) else 'unlit'}",
            ])
            panels = [view]
            rgb_frame = read_bgr(rgb) if rgb is not None else None
            if rgb_frame is not None:
                h = view.shape[0]
                scale = h / rgb_frame.shape[0]
                panels.append(cv2.resize(rgb_frame, (int(rgb_frame.shape[1] * scale), h)))
                put_lines(panels[-1], [f"RGB {args.rgb}"])
            cv2.imshow("faceid camera probe (q quit, s save)", np.hstack(panels))

            key = cv2.waitKey(1) & 0xFF
            if key == ord("q"):
                break
            if key == ord("s"):
                CAPTURES.mkdir(parents=True, exist_ok=True)
                stamp = time.strftime("%Y%m%d-%H%M%S")
                cv2.imwrite(str(CAPTURES / f"ir-{stamp}.png"), gray)
                if rgb_frame is not None:
                    cv2.imwrite(str(CAPTURES / f"rgb-{stamp}.png"), rgb_frame)
                print(f"saved frames to {CAPTURES} (git-ignored)")
    finally:
        ir.release()
        if rgb is not None:
            rgb.release()
        cv2.destroyAllWindows()

    if all_means:
        m = np.array(all_means)
        tail: collections.deque[float] = collections.deque(all_means[-WINDOW:], maxlen=WINDOW)
        print("\n--- IR summary ---")
        print(f"frames {len(m)}, mean brightness {m.mean():.1f} (range {m.min():.1f}..{m.max():.1f})")
        print(f"strobe ratio (last {len(tail)} frames): {strobe_ratio(tail):.2f}")
        print("verdict:", verdict(float(m.mean()), strobe_ratio(tail)))
        print("Write this down in docs/hardware.md and docs/phase1-results.md.")


if __name__ == "__main__":
    main()

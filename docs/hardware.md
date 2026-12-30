# Hardware

Record every camera we test. For each one, include: model, USB VID:PID, v4l2 nodes and formats, IR emitter control (XU unit, selector, bytes), whether it strobes alternate frames, and notes.

## Reference laptop
- Camera: Syntek "Integrated RGB Camera", USB `174f:11b3`
- `/dev/video0`: RGB, MJPG, 640x360 … 2592x1944 (1280x720, 1920x1080, 2560x1440 available)
- `/dev/video2`: IR, GREY (8-bit), 640x360, **15 fps only** (one discrete interval, 0.067 s)
- `/dev/video1`, `/dev/video3`: metadata nodes

### IR emitter (Phase 0, checked 2026-12-23)
- **Works out of the box. No `linux-enable-ir-emitter` and no XU control needed.** The emitter fires on its own whenever the IR stream is open.
- **It strobes: every other frame is lit.**
  - Lit frames: mean brightness about 26–32, pixels up to about 245, a structured image (std about 36–44).
  - Unlit frames: almost pure black (mean 0.00–0.01, max pixel 2).
  - The pattern held for all 150 frames (`camera_probe.py`, strobe ratio 1.00).
- Consequences:
  - Only **7.5 lit frames per second** (15 fps ÷ 2). Run detection and embedding on lit frames only. For example, K = 2 of N = 3 lit frames needs about 270–400 ms of capture.
  - The unlit frames are a **free liveness signal**. A real face lit by the emitter changes strongly between lit and unlit frames, while a phone screen glows on its own in both.
  - Unlit frames are black even with room lights on, so ambient IR is low indoors. Sunlight will still need testing.
- UVC extension units on the IR function, for reference if control is ever needed:
  - unit 3 `{0f3f95dc-2632-4c4e-92c9-a04782f43bc8}`, 2 controls
  - unit 4 `{63610682-5070-49ab-b8cc-b3855e8d221d}`, 18 controls
- Measurement command: `python prototype/scripts/camera_probe.py --no-rgb --headless --frames 150`

### C++ camera check

From the repository root, build and run the check as your usual user:

```sh
cmake --preset release && cmake --build --preset release
build/release/src/cli/faceid doctor --camera
```

The command reads 30 frames from `/dev/video2` and reports the resolution, frame rate, time to the first frame and first confirmed lit frame, and counts of lit, unlit, and unknown frames. It takes about two seconds and saves no images. The first frame is reported as unknown because it has no previous frame for comparison. Watch the camera indicator to check that it goes out when the command exits.

Use `doctor --camera /dev/videoN` to select a different device. A capture error or missing strobe produces a nonzero exit status.

Verified on the reference laptop on 2026-12-27. It reported 640 × 360 GREY at 15.0 fps, with 15 lit, 14 unlit, and one unknown frame. The first confirmed lit frame took 387–388 ms after idle and 295 ms on an immediate reopen. The driver stopped streaming successfully and the next command reopened the device. The 300 ms target for the first usable frame is still open after idle.

### Ambient IR measurement (2026-12-30)

In brighter ambient lighting, `python prototype/scripts/camera_probe.py --no-rgb --headless --frames 60` reported:
- `frames 60, mean brightness 32.5 (range 20.9..41.5)`
- `strobe ratio (last 30 frames): 1.00`
- `14.2 fps` (frame 30 mean `26.4`, frame 60 mean `26.6`)

The emitter still alternated cleanly on every pair, but ambient IR lifted the unlit baseline well above the old `kUnlitMean = 2` cutoff, causing `faceid doctor --camera` to report `0 lit, 0 unlit, 30 unknown`. The C++ strobe classifier (`src/libfaceid/ir_strobe.hpp`) now uses a relative alternating delta (`>= 8.0`, matching `camera_probe.py`'s `FLIP_DELTA`) and fails closed on steady, saturated, or non-alternating scenes.

Re-verified live with the rebuilt `faceid doctor --camera` on 2026-12-30: `640 x 360 GREY, 15.0 fps`, `First frame: 325 ms`, `Mean brightness: 33.0 (range 19.6..50.6, max delta 29.1)`, `15 lit, 14 unlit, 1 unknown`, `First confirmed lit frame: 389 ms`.

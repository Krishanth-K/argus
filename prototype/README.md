# Prototype (Phase 1)

Throwaway Python code for fast experiments. The **findings** are what I keep: they go in `docs/phase1-results.md`. It uses the same models as the C++ code will (YuNet + SFace through OpenCV), so the numbers carry over.

## Setup (once)
```sh
models/fetch.sh                      # download YuNet + SFace, verify checksums
cd prototype
python3 -m venv .venv && source .venv/bin/activate
pip install -r requirements.txt
cd scripts
```

## Step 1: cameras and the IR emitter
```sh
python camera_probe.py               # IR + RGB side by side, live brightness stats
python camera_probe.py --no-rgb      # IR only
python camera_probe.py --headless --frames 150   # no window, stats only
```
Run it in a **dark room**. On quit it prints a verdict: emitter strobing, steady on, or off. If it's off, the next step is `linux-enable-ir-emitter` (AUR). Press `s` to save frames to `prototype/captures/` (git-ignored).

My camera's result is in `docs/hardware.md`: strobing, no setup needed.

## Step 2: enroll and watch the match score
```sh
python face_demo.py enroll --camera ir    # follow five pose prompts; saves 20 embeddings
python face_demo.py verify --camera ir    # live score vs your templates
python face_demo.py enroll --camera rgb   # same for RGB, to compare
python face_demo.py verify --camera rgb
```
In IR mode, both scripts skip the unlit (black) frames from the strobing emitter. On quit, `verify` prints the score range it saw. Try different conditions (angles, glasses, a dark room, another person, a photo on a phone) and note the numbers.

## Record and evaluate separate attempts

Run each attempt with one consenting subject or one presentation in front of your own camera.

```sh
python face_demo.py verify --camera ir --headless --seconds 4 --session genuine-01 --truth genuine
python face_demo.py verify --camera ir --headless --seconds 4 --session print-01 --truth print
python evaluate.py ../data/sessions/*.json --threshold 0.65 0.70 0.75 --required 2 --window 3
```

Use `impostor` and `screen` for those sessions. For each attempt, the report applies the calibrated vote across eligible IR frames and counts the final accept or reject once. Passing `--min-emitter-delta` and `--min-emitter-deviation` together adds adjacent-frame emitter measurements to the vote. Record the genuine, impostor, print and screen counts in [Phase 1 results](../docs/phase1-results.md). Use held-out sessions to verify the chosen settings.

## Data rules
Embeddings go in `prototype/data/` and frames in `prototype/captures/`. Both are git-ignored, so never save them anywhere else. Get consent before capturing anyone else.

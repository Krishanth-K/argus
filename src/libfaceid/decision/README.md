# Authentication decision

AI agents and other contributors: **do not write code here.** You can review it and suggest changes in PRs.

This is the security heart of faceid. It decides "unlock or not" from the per-frame results. I design the header and the implementation.

## What it must do
**Input:** a stream of per-frame results from the pipeline:
- the best match score (cosine similarity against my templates)
- the stream kind (RGB or IR)
- the liveness signals (Phase 5)
- the illumination flag and observation time

The daemon skips frames rejected by the quality gate before calling `observe`.

**Config** (from `/etc/faceid/config.toml`): the IR threshold (provisionally 0.70), K and N (K matching frames out of the last N), the timeout, and the required liveness checks.

An observation can leave the attempt pending or produce `match`, `spoof_suspected` or `timeout`. The [daemon](../../../docs/HANDOFF.md#one-authentication-attempt) supplies the separate score-only diagnostic results `no_match` and `no_face`.

## Rules to get right
- Never decide `match` from a single frame.
- RGB-only evidence can never produce `match`. IR is always required (ADR 0003).
- A single strong spoof signal beats any number of good match scores.
- Running out of time is `timeout`, never `match`.
- Make it pure logic: no camera or OpenCV calls. Then it's easy to unit-test with fake inputs in `tests/unit/`.

## Implementation

`Decision` accepts eligible lit IR measurements until a terminal outcome or the attempt deadline. A usable score enters the rolling window. A positive vote also requires a live signal. The reference emitter limits are experimental. The daemon owns capture, elapsed time, and the meaning of individual liveness signals. The unit tests exercise votes, window expiry, spoof rejection and timeout with synthetic inputs.

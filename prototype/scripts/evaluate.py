"""Evaluate whole IR verification sessions without loading images or embeddings."""

from __future__ import annotations

import argparse
import json
import math
from collections import deque
from pathlib import Path

LABELS = ("genuine", "impostor", "print", "screen")


def load_session(path):
    session = json.loads(path.read_text(encoding="utf-8"))
    if session["camera"] != "ir" or session["truth"] not in LABELS:
        raise ValueError(f"{path}: expected a labelled IR session")
    for frame in session["frames"]:
        for key in ("cosine", "emitter_delta", "emitter_deviation"):
            value = frame[key]
            if value is not None and (
                not isinstance(value, (float, int)) or not math.isfinite(value)
            ):
                raise ValueError(f"{path}: invalid {key}")
    return session


def accepts(session, threshold, required, window, delta, deviation):
    votes = deque(maxlen=window)
    for frame in session["frames"]:
        score = frame["cosine"]
        if score is None:
            continue
        live = delta is None or (
            frame["emitter_delta"] is not None
            and frame["emitter_delta"] >= delta
            and frame["emitter_deviation"] is not None
            and frame["emitter_deviation"] >= deviation
        )
        votes.append(live and score >= threshold)
        if sum(votes) >= required:
            return True
    return False


def rate(numerator, denominator):
    if not denominator:
        return "n/a"
    return f"{numerator}/{denominator} ({numerator / denominator:.2%})"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sessions", type=Path, nargs="+")
    parser.add_argument(
        "--threshold", type=float, nargs="+", default=[i / 100 for i in range(50, 96)]
    )
    parser.add_argument("--required", type=int, default=2)
    parser.add_argument("--window", type=int, default=3)
    parser.add_argument("--min-emitter-delta", type=float)
    parser.add_argument("--min-emitter-deviation", type=float)
    args = parser.parse_args()
    delta, deviation = args.min_emitter_delta, args.min_emitter_deviation
    if not 2 <= args.required <= args.window <= 30 or not all(
        0 < x <= 1 for x in args.threshold
    ):
        parser.error("expected 2 <= required <= window <= 30 and thresholds in (0, 1]")
    if (delta is None) != (deviation is None):
        parser.error("provide both emitter thresholds or neither")
    if delta is not None and not (0 < delta < 255 and 0 < deviation < 128):
        parser.error("emitter thresholds are outside the valid range")
    try:
        sessions = [load_session(path) for path in args.sessions]
    except (OSError, ValueError, KeyError, TypeError) as error:
        parser.error(str(error))
    totals = {
        label: sum(session["truth"] == label for session in sessions)
        for label in LABELS
    }
    print("threshold\tfalse rejects\timpostor accepts\tprint accepts\tscreen accepts")
    for threshold in args.threshold:
        accepted = dict.fromkeys(LABELS, 0)
        for session in sessions:
            accepted[session["truth"]] += accepts(
                session, threshold, args.required, args.window, delta, deviation
            )
        print(
            threshold,
            rate(totals["genuine"] - accepted["genuine"], totals["genuine"]),
            *(rate(accepted[label], totals[label]) for label in LABELS[1:]),
            sep="\t",
        )


if __name__ == "__main__":
    main()

# 0003. IR is required for every unlock: no RGB-only mode

- Status: accepted
- Date: 2026-12-23

## Context
A phone presentation passed the RGB-only prototype. On the reference IR camera the detector found no face in the same presentation. Printed-photo resistance remains unverified. See the [prototype results](../phase1-results.md).

## Decision
- faceid **never unlocks on RGB evidence alone**, for any PAM service. Every match needs IR frames.
- The "convenience" tier is removed. There is one policy, and IR is always required.
- RGB may only add evidence on top of IR, never produce a match by itself. Example: the RGB/IR consistency check, where a face in RGB but no face in IR counts as a spoof.
- On a machine without an IR camera, faceid doesn't offer face unlock, and `faceid doctor` reports it as unsupported.
- Wire protocol: `require_ir` stays in `FACEID/1` for compatibility (it's a frozen contract), but the daemon **always** requires IR and treats `require_ir=0` as `1`. The field gets dropped if there's ever a `FACEID/2`.

## Consequences
- Simpler policy, with no tier logic in the config, the daemon or my decision code.
- Fewer supported laptops (IR cameras only). I accept that: an unlock that a photo can beat is worse than none.
- The RGB anti-spoof CNN (MiniFASNet) is no longer needed for v1. It's only worth adding later if IR liveness checks miss something.
- Reopening RGB-only would need a new ADR, backed by an anti-spoof method validated against phone and print attacks.

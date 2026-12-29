# AGENTS.md: rules for contributors and AI agents

Read `docs/PLAN.md` first. It is the source of truth for architecture, phases, workstreams and ownership.

## Ownership (PLAN §2): read this before writing any code
- **Mine only, never write code here:** `pam/` (the PAM module, C) and `src/libfaceid/decision/`. You may review it and explain it to me.
- **I review every line:** the daemon, camera, pipeline, storage and liveness code. Keep diffs small and explain the non-obvious parts in the PR. I'm strong in C/C++ fundamentals and still learning the domain (V4L2, PAM, CV), so explain the domain concepts, not the syntax.
- **AI may write freely (I skim):** CMake, CLI parsing, config, systemd units, CI, packaging.

## Build & test
```sh
cmake --preset debug && cmake --build --preset debug && ctest --preset debug
```
- The debug preset builds with ASan + UBSan, and warnings are errors (`-Werror`). Keep it clean.
- Format with `clang-format -i` (style in `.clang-format`). Run `clang-tidy -p build/debug <file>` on new code.
- Python prototype: see `prototype/README.md`.

## C++ rules
- C++20. RAII for every resource (fds, mmaps, the emitter state, sockets). No raw `new` or `delete`, and no manual `close()` outside a destructor.
- Prefer `std::optional` or return values over exceptions on hot paths. Exceptions are fine for construction failures.
- No global mutable state. No threads unless the plan says so (§7.8).
- C code (`pam/`): C11, fixed-size buffers, check every return value.

## Frozen contracts (change only through an ADR in docs/adr/)
- `include/faceid/protocol.h` and `protocol.hpp`: the wire protocol (ADR 0002)
- `include/faceid/frame.hpp`: camera → pipeline
- `include/faceid/pipeline.hpp`: pipeline → daemon

## Safety rules (non-negotiable)
1. **No lockouts.** Never edit `/etc/pam.d/system-auth`, `sudo`, `login` or a greeter's config without an open root shell. Always use `auth sufficient pam_faceid.so`. Test with `pamtester faceid-test $USER authenticate` first.
2. **Fall through to the password.** Any error results in `PAM_AUTHINFO_UNAVAIL` or `PAM_IGNORE`.
3. **No ML in the PAM process.** The PAM module only talks to `faceidd` over the socket.
4. **No biometric data in git:** no face images, embeddings, templates, eval datasets or model weights.
5. **No images or embeddings in logs**, unless debug dumping is explicitly enabled (and stored root-only).
6. Check model **licenses** before adding any weights (InsightFace weights are non-commercial).

## Workflow
- One branch per feature, small PRs. Mention the phase and workstream (PLAN §9–10).
- Record design decisions as ADRs (`docs/adr/0000-template.md`).
- Update `docs/status.md`. Add new camera hardware to `docs/hardware.md`.

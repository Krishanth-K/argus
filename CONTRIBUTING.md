# Contributing to faceid

Start with the [project plan](docs/PLAN.md) for architecture and ownership and the [status page](docs/status.md) for open work and hardware verification. Use one branch per feature. In a small pull request, identify the phase and workstream from sections 9 and 10 of the plan and describe how you checked the change.

## Who implements each part?

| Area | How to contribute |
| --- | --- |
| `pam/` and `src/libfaceid/decision/` | The maintainer writes all code here. Reviews, explanations and reports are welcome. |
| Daemon, camera, pipeline, storage and liveness | Contributors can draft changes. The maintainer reviews every line. Explain domain choices such as how the camera distinguishes lit frames or how a capture error reaches PAM. |
| CMake, CLI parsing, config, systemd units, CI and packaging | Contributors can implement these directly. |

The [wire protocol](include/faceid/protocol.h) and its [C++ helpers](include/faceid/protocol.hpp), the [camera frame](include/faceid/frame.hpp) and the [pipeline interface](include/faceid/pipeline.hpp) are frozen contracts. Propose changes through an architecture decision record in `docs/adr/` using the [ADR template](docs/adr/0000-template.md). Record design decisions there and update the status page with completed work and remaining verification. See the [contributor rules](AGENTS.md) for language and ownership details.

## Build and review

Install the [build dependencies](README.md#start-with-the-camera), Clang tools and Python 3. From the repository root run

```sh
cmake --preset debug && cmake --build --preset debug && ctest --preset debug
cmake --preset release && cmake --build --preset release && ctest --preset release
python3 -B tests/integration/test_pam.py build/release/pam/pam_faceid.so
git ls-files -z '*.c' '*.h' '*.cpp' '*.hpp' | xargs -0 clang-format --dry-run -Werror
```

Debug enables ASan and UBSan. Format changed C/C++ files with `clang-format -i <file>` and run `clang-tidy -p build/debug <file>` on new implementation files. The PAM fixture uses a temporary service directory and socket. An ordinary user exercises rejection of an unprivileged peer. See the [integration guide](docs/integration/README.md#local-build-checks) for the trusted-peer test in a user namespace.

For live PAM testing, keep an attended root recovery shell open, start with `sudo pamtester faceid-test "$USER" authenticate`, and verify password fallback before changing a login service. Use `auth sufficient pam_faceid.so` and preserve the existing password path. Follow the service-specific [installation and recovery guide](docs/integration/arch-sddm.md).

## Report hardware or a bug

Use the IR camera issue form for a new camera or a capture problem. Run `build/release/src/cli/faceid doctor --camera /dev/videoN` with your IR node. Include USB vendor and product IDs, V4L2 format, resolution, frame rate, emitter behavior and the reported lit/unlit/unknown counts or error. Record verified devices in the [hardware notes](docs/hardware.md).

For other bugs, include the package revision or commit, environment, steps and expected and observed behavior. Share only redacted excerpts. Keep face images, embeddings, enrollment templates, keys, model weights and participant-level data out of issues, pull requests and Git. Report suspected security problems through the [private reporting procedure](SECURITY.md).

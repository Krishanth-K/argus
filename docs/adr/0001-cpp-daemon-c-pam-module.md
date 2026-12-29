# 0001. C++ daemon and libraries, C PAM module, Python prototype

- Status: accepted
- Date: 2026-12-23

## Context
I'm fluent in C and C++, not Rust, and I want to be able to read, explain and defend every part of this project. The PAM module runs as root inside sudo and the login screens. OpenCV ships a ready face pipeline in C++ (`FaceDetectorYN`, `FaceRecognizerSF`). Linux-PAM's API is C.

## Decision
- Daemon, CLI and shared library in **C++20**, built with CMake + Ninja.
- PAM module in **C11**. I write it myself, directly against libpam.
- **Python** only in `prototype/` for Phase 1 experiments, using the same ONNX models.

## Alternatives considered
- **Rust:** the compiler enforces memory safety (the borrow checker). I rejected it because I can't review Rust yet, so I'd end up shipping auth code I couldn't verify myself. OpenCV bindings in Rust are also painful to build.
- **Python daemon:** fastest to write, but slow startup and fragile packaging, which is what broke Howdy.

## Consequences
- Memory safety is my responsibility. Mitigations: RAII everywhere, no raw new or delete, `-Werror`, ASan + UBSan in debug builds, clang-tidy, and a tiny PAM module.
- Direct access to OpenCV, V4L2, libsodium, tpm2-tss and libsystemd with no binding layers.

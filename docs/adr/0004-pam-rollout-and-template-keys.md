# 0004. Privileged socket and staged face authentication

- Status: accepted
- Date: 2026-12-27

## Context

Enrollment can grant future authentication for an account. The reference camera alternates lit and unlit frames. The existing measurements establish that a phone screen can disappear in IR. Printed-photo results and attempt-level false accept and reject rates are still missing.

## Decision

- The installed Unix socket uses mode 0600. The daemon checks the peer UID on every connection. The PAM module checks that its peer UID is root before sending a request. This changes socket access policy while retaining the `FACEID/1` wire format.
- The package ships with face authentication disabled and an explicit PAM service allow-list. Enrollment and score diagnostics can run during evaluation. A diagnostic request cannot return `match`.
- Production authentication requires an active local graphical login session, an open lid when the kernel exposes lid state, and per-frame lit IR, cosine, and calibrated emitter evidence. The vote requires at least two matching frames. Printed-photo and screen evaluation gate rollout.
- Templates use libsodium XChaCha20-Poly1305 with a fresh random nonce. The associated data binds the file to the account and model fingerprint. Writes replace an encrypted file atomically in the private state directory.
- A local deployment can use a private key file. An operator can select a systemd encrypted credential for TPM-backed deployments. Credential mode fails if systemd supplies no usable key.

## Consequences

The device can be exercised from the CLI before activation in PAM. The packaged PAM sample goes under the documentation data directory for deliberate installation as a separate test service. Desktop services with a PAM caller outside a local graphical session require target-specific verification. [systemd credential documentation](https://www.freedesktop.org/software/systemd/man/latest/systemd.exec.html)

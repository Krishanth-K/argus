# Face ID implementation handoff

This is the engineering history through the initial SDDM rollout. For current software, hardware coverage, suspend behavior and open tests, see [project status](status.md) and the [desktop guide](integration/kde-lockscreen.md).

| If you want to… | Start here |
| --- | --- |
| Build, install, upgrade, enroll, test, enable SDDM or recover | [Arch and SDDM runbook](integration/arch-sddm.md) |
| Understand how a face turns into a PAM result | [One authentication attempt](#one-authentication-attempt) |
| Find installed files or local build outputs | [Files outside Git](#files-outside-git) |
| Understand the two immediate password prompts | [Failure history](#failure-history) |
| Check what was actually proven | [Verification and remaining work](#verification-and-remaining-work) |
| Continue development | [Project plan](PLAN.md), [phase status](status.md), [architecture](architecture.md) and [contributor rules](../AGENTS.md) |

## Starting point and scope

After the hardware probe, the Python prototype could enroll and score faces and an experimental `pam_exec` service called Python. The C++ project already had build presets, public interfaces, protocol parsing, embedding math, 11 tests and service skeletons. See [hardware notes](hardware.md), [original results](phase1-results.md) and [the IR requirement](adr/0003-ir-required-no-rgb-only.md).

The implementation added the C++ camera, recognition pipeline, encrypted enrollment store, decision policy, socket daemon, CLI, C PAM module, tests, Arch package and a separate SDDM option. It also extended the Python experiments. The user authorized implementing the two normally reserved areas, `pam/` and `src/libfaceid/decision/`, for this work. The ownership rules still apply to future changes.

The frozen [C protocol](../include/faceid/protocol.h), [C++ protocol](../include/faceid/protocol.hpp), [frame](../include/faceid/frame.hpp) and [pipeline](../include/faceid/pipeline.hpp) contracts were unchanged. The existing [embedding comparison](../src/libfaceid/embedding.cpp) is reused. No weights, face images, embeddings, templates, private keys or evaluation data were committed.

## One authentication attempt

```mermaid
flowchart TD
    A["PAM service asks to authenticate a user"] --> B["pam_faceid.so checks caller context"]
    B -->|Eligible| C["Private Unix socket"]
    C --> D["faceidd validates peer, account, policy, session and lid"]
    D --> E["Load encrypted templates and check rate limit"]
    E --> F["Capture alternating IR frames"]
    F --> G["YuNet finds a face and five landmarks"]
    G --> H["Quality checks and SFace embedding"]
    H --> I["Best cosine score and paired emitter evidence"]
    I --> J{"Two positive votes in the last three eligible frames?"}
    J -->|Yes| K["Return match to PAM"]
    J -->|Time remains| F
    J -->|Deadline| L["Continue to password"]
    B -->|Skipped or unavailable| L
    D -->|Denied| L
    E -->|Unavailable| L
```

### 1. PAM and the socket

The application selects a PAM service. Its `auth sufficient pam_faceid.so timeout=4000` entry loads [the C module](../pam/pam_faceid.c). The module reads the user and service, skips remote host and SSH indicators, checks token lengths and arguments, and shows “Looking for your face…” unless PAM requested silence. It uses fixed buffers and a nonblocking Unix socket with a monotonic deadline. No camera or OpenCV code runs inside the login process.

[Protocol v1](adr/0002-text-line-protocol.md) uses newline-terminated messages of at most 1024 bytes. PAM sends one `AUTH` request with the user, service, timeout and `require_ir=1`. The daemon always requires IR even if a client supplies 0. PAM verifies the socket peer is root and validates the reply fields before accepting a match. The CLI also supports a same-user daemon on an explicitly selected private test socket.

| Returned result or condition | PAM behavior |
| --- | --- |
| Valid `match` with elapsed time | `PAM_SUCCESS` |
| Remote request or `not_enrolled` | `PAM_IGNORE` |
| `no_match`, `no_face`, `spoof_suspected` or `timeout` | `PAM_AUTH_ERR` |
| Untrusted peer, transport failure, malformed reply, unavailable camera, busy or daemon error | `PAM_AUTHINFO_UNAVAIL` |

The sufficient control lets non-success continue to the remaining password stack. On success, a prior failed required check still matters. See the [PAM control rules](https://man.archlinux.org/man/pam.d.5.en). Account and session management remain separate. The module's credential entry point returns `PAM_IGNORE`.

### 2. Daemon and local session

[The daemon](../src/faceidd/main.cpp) takes one listening socket from systemd or binds a standalone socket in a private directory. It reads the configuration, loads the models and opens the store before signalling readiness. The installed service uses a private temporary directory, a read-only system tree, a restricted device policy allowing video capture, restrictive file creation permissions and disabled core dumps.

The listener uses epoll. It checks the peer UID against the daemon owner, normally root, and requires a valid peer PID. One worker handles one request at a time. A concurrent request gets `busy`. An idle daemon exits after about 120 seconds. The enabled socket can start it again. The [handler](../src/faceidd/session.cpp) uses a one-second request read deadline and a 500 ms reply budget.

For normal authentication, the handler validates the account and request, checks the global switch and service allow-list, then checks the session and lid. A missing kernel lid directory is tolerated. A closed or unreadable lid there blocks face authentication.

| Request | How the session is checked |
| --- | --- |
| Ordinary enabled service | The caller PID must resolve to an active, local X11 or Wayland session attached to a seat. |
| `faceid-test` | If logind returns `-ENODATA` for the PID, only this isolated test can use the process owner's display. Owner and requested account must match. The graphical, active and local checks still run. |
| `sddm` | The client must belong to `sddm.service`. The active session on seat0 must belong to the SDDM account and have class `greeter`. The normal graphical and local checks still apply. See [ADR 0005](adr/0005-sddm.md). |
| `faceid-diagnostic` | The privileged CLI score test skips the authentication policy and vote. It cannot report a successful login. |

For enrolled users, the default limit is five counted failures per account in a rolling minute. A match clears that account's history. Camera unavailability and attempts rejected before capture do not add a failure. The counter lives in daemon memory. It is separate from PAM's password lockout tracking.

### 3. IR camera and vision

[The V4L2 implementation](../src/libfaceid/v4l2_ir_camera.cpp) opens the reference Syntek IR node at `/dev/video2`. It uses single-plane GREY video, requests four memory-mapped buffers and copies each frame before returning the buffer to the driver. Capture has a one-second frame wait. Resource owners stop streaming, unmap buffers and close the device when the attempt ends. Automatic discovery requires exactly one suitable GREY streaming node.

The emitter strobes automatically. The driver gives a sequence number for each frame. The code classifies a frame only when two consecutive sequence numbers cross the mean brightness cutoff of 2. The first frame, repeated brightness states and sequence gaps give unknown illumination. At 15 fps this camera produces roughly 7.5 lit frames per second.

[The OpenCV pipeline](../src/libfaceid/opencv_pipeline.cpp) uses YuNet to select the largest valid detection at a detector threshold of 0.8. It checks image dimensions, darkness, face size of at least 80 pixels on each side, pose from five landmarks, face brightness and blur. SFace straightens and crops the face, then produces 128 values. The embedding class normalizes the vector. Cosine similarity compares its direction to each saved sample. The highest comparable score across all labels is used.

### 4. Evidence and voting

The handler pairs a lit frame with the preceding unlit frame of the same dimensions, at most 150 ms apart. It subtracts pixel values in the central face region and measures both the mean brightness change and the spatial standard deviation of that change. Both configured limits must pass. Missing or insufficient evidence produces `Unavailable`. A strong IR response alone does not demonstrate resistance to a printed photo.

[Decision](../src/libfaceid/decision/decision.cpp) keeps a rolling window of finite scores on lit IR frames. A vote is positive only with live evidence and a score at or above 0.70. Two positives in the last three eligible frames are sufficient. A frame rejected before scoring adds no vote. A scored frame with unavailable evidence votes negative. The deadline or an explicit spoof signal can terminate an attempt. The current emitter calculation supplies live or unavailable evidence. There is no production RGB comparison or separate trained spoof classifier.

### 5. Enrollment, storage and model changes

`faceid enroll` asks for center, slight left, slight right, slight up and slight down. Four accepted samples per prompt give 20 embeddings. The handler waits 550 ms after each prompt, spaces samples by at least 300 ms and requires detection confidence of at least 0.90. It has 60 seconds overall. The prompts guide the person. The quality gate rejects extreme poses without verifying the exact requested direction.

Each account may have eight labels, each holding up to 32 samples. Enrollment uses label `default` unless specified. Reusing a label replaces it after capture succeeds. Listing returns label names. Removing a label removes that entry. Removing the final label or omitting the label on removal deletes the account's template file.

[TemplateStore](../src/libfaceid/template_store.cpp) verifies ownership and permissions. Files carry the `FIDT` header, version 1, model ID, fingerprint, fresh nonce and authenticated ciphertext. The fingerprint comes from both model files. Libsodium XChaCha20-Poly1305 binds the header and account name to the encrypted data. The store publishes through a temporary file, synchronization and atomic replacement. A model mismatch, damaged file or wrong key prevents using those templates. Preserve the key with any protected backup of the templates. A newly generated key cannot recover old enrollments.

The trial deployment uses a private 32-byte key. An optional systemd credential named `faceid.key` can supply it instead. TPM provisioning remains untested. See [the key decision](adr/0004-pam-rollout-and-template-keys.md) and [credential instructions](integration/README.md#tpm-backed-template-key).

## Files outside Git

### Installed by the Arch package

The following 11 non-directory paths came from `pacman -Qlq faceid`. The packaged config is marked for preservation. The host's copy has deliberate local edits. Package verification reported zero altered non-backup files and the expected config differences. Both downloaded model checksums passed.

| Installed path | Origin and function |
| --- | --- |
| `/usr/bin/faceid` | CLI from `src/cli/`. Sends requests or runs a local camera, model or config command. |
| `/usr/bin/faceidd` | Root daemon from `src/faceidd/`, linked with the static core library. |
| `/usr/lib/security/pam_faceid.so` | PAM module from `pam/pam_faceid.c`. Installation alone does not add it to a PAM service. |
| `/etc/faceid/config.toml` | Starts from `dist/config.toml`. Local policy and paths, mode 0644 on this host. |
| `/usr/lib/systemd/system/faceidd.service` | Configured service template from `dist/systemd/`. |
| `/usr/lib/systemd/system/faceidd.socket` | Listening socket unit from `dist/systemd/`. |
| `/usr/share/faceid/models/fetch.sh` | Installed download and checksum helper from `models/`. |
| `/usr/share/faceid/models/checksums.sha256` | Expected model hashes from the existing checksum manifest. |
| `/usr/share/faceid/pam.d/faceid-test` | Sample isolated service to copy deliberately. |
| `/usr/share/man/man1/faceid.1.gz` | Compressed command reference from `dist/man/faceid.1`. |
| `/usr/share/man/man8/faceidd.8.gz` | Compressed daemon reference from `dist/man/faceidd.8`. |

### Created separately or managed at runtime

| Path | Origin, lifetime and observed state |
| --- | --- |
| `/usr/share/faceid/models/face_detection_yunet_2023mar.onnx` | Downloaded YuNet detector. The package provides only the fetcher and checksums. |
| `/usr/share/faceid/models/face_recognition_sface_2021dec.onnx` | Downloaded SFace recognizer. Keep its version consistent with enrollments. |
| `/etc/faceid/key` | Created by `faceidd --init-key`. Verified root-owned mode 0600 by metadata only. |
| `/var/lib/faceid/` | systemd state directory, root-owned mode 0700. Enrollment writes `<account>.tpl` with mode 0600. Private template contents were not inspected. |
| `/etc/systemd/system/sockets.target.wants/faceidd.socket` | Enablement symlink to the packaged socket unit. The socket was enabled and active. |
| `/run/faceid/faceid.sock` | Runtime Unix socket, root-owned mode 0600. Recreated by systemd. |
| `/etc/pam.d/faceid-test` | Separate root-owned mode 0644 copy installed for pamtester. The earlier copy's comment omits sudo. Use the command below. |
| `/etc/pam.d/sddm` | Existing Arch file modified manually at rollout. Six lines were inserted above the original `auth include system-login`. See the [exact patch](../dist/pam.d/sddm.patch). |

The service writes operational messages to the system journal. The project did not configure a raw-frame or embedding log. The prototype can deliberately save local captures and samples. Keep those private. No host PAM changes to `system-auth`, `login`, `sudo`, `kde`, `sddm-greeter` or `sddm-autologin` were part of the installation.

## Configuration reference

The [shipped TOML](../dist/config.toml) and the [parser](../src/faceidd/config.cpp) define defaults. The values below describe one laptop. The thresholds have not been calibrated across users, devices or presentation attacks.

| Setting | Fresh package | Observed laptop | Meaning |
| --- | --- | --- | --- |
| `camera.ir_device` | `""` (auto-discover) | `/dev/video2` | Absolute path. An empty string requests unique-device discovery. |
| `emitter.enabled` | false | false | Manual control is unsupported. The reference device strobes on its own. |
| `auth.enabled` | false | true | Global face switch. Requires both positive emitter limits. |
| `auth.timeout_ms` | 4000 | 4000 | Range 250–10000. The shorter of this and the request limit applies. PAM also enforces its own deadline. |
| `auth.frames_required` | 2 | 2 | Minimum 2, at most the window size. |
| `auth.frames_window` | 3 | 3 | Rolling window of 2–30 scored frames. |
| `auth.max_attempts` | 5 | 5 | Range 1–50 per account per rolling minute. |
| `thresholds.ir` | 0.70 | 0.70 | Greater than 0 and at most 1. TOML may show the equivalent floating-point representation `0.69999999999999996`. |
| `thresholds.min_emitter_delta` | Unset | 1.0 | Mean change, greater than 0 and below 255 when enabled. |
| `thresholds.min_emitter_deviation` | Unset | 1.0 | Spatial deviation, greater than 0 and below 128 when enabled. |
| `services.faceid-test` | true | true | Isolated PAM service. Still requires the global switch. |
| `services.sddm` | Absent | true | Absent means denied. The operator opted in and applied the PAM patch. |
| `services.sudo`, `services.polkit-1` | false | false | Neither service was enabled. Other missing service names are denied. |
| `paths.models` | `/usr/share/faceid/models` on Arch | Default | Directory containing both verified ONNX weights. |
| `paths.templates` | `/var/lib/faceid` | Default | Private encrypted template directory. |
| `paths.key` | `/etc/faceid/key` on Arch | Default | Private key file for the installed daemon. |
| `paths.tpm_credential` | false | Default | When enabled, load `faceid.key` from the systemd credential directory. |

The [config editor](../src/cli/config_command.cpp) accepts a scalar TOML value, checks ownership and permissions, validates the candidate file and renames it into place. Rewriting the file can change formatting and remove comments. Restart `faceidd.service` to load changes. The editor can operate on a separate test file with `config --file FILE`. An upgrade preserves local configuration through the package backup rule.

## Operating and diagnosing the installation

Use the [complete Arch runbook](integration/arch-sddm.md) for package construction, installation, first-time key creation, pose prompts, test activation, SDDM and recovery. Build from the project root with a separate `BUILDDIR` under `build/arch`. The checkout already has a real `src/` tree, so avoid a default clean makepkg run in the project root. A `PKGBUILD` describes how to build the archive, `makepkg` creates it, and `pacman -U` installs or upgrades from the local archive.

### Useful checks on the reference laptop

Run account commands in a normal local terminal so the shell expands `$USER` to the intended person. The private socket requires elevation. The direct camera check needs device access and an idle camera.

```sh
pacman -Q faceid
systemctl is-enabled faceidd.socket
systemctl is-active faceidd.socket
sudo faceid doctor
sudo faceid config get auth.enabled
sudo faceid config get services.faceid-test
sudo faceid list --user "$USER"
faceid doctor --camera /dev/video2
sudo faceid test --user "$USER"
sudo pamtester faceid-test "$USER" authenticate
sudo journalctl -b -u faceidd.service -n 25 --no-pager
```

| Operation | What it proves or changes |
| --- | --- |
| `doctor --camera` | Opens the selected camera directly and reports 30 frames, timing and strobe counts. It saves no pictures. |
| `doctor` | Sends `STATUS` and reports daemon reachability and the global authentication switch. It does not validate each service, model score or local session. |
| `models fetch` | Runs the installed fetch helper and verifies both model files. |
| `enroll --user USER [--label LABEL]` | Sends `ENROLL`, displays `PROGRESS` poses and saves the finished label. |
| `list --user USER` | Sends `LIST` and prints labels or reports no enrollment. |
| `test --user USER` | Sends diagnostic `AUTH`. A score makes the CLI exit successfully even below threshold. The diagnostic never returns a face match. |
| `remove --user USER [--label LABEL]` | Sends `REMOVE`. Without a label, this deletes every enrollment for the account. |
| `config get KEY` and `config set KEY TOML_VALUE` | Read or change the file locally. A missing key can return an error even where the daemon has a default. |
| `pamtester faceid-test` | Exercises the installed PAM stack. To distinguish password success from face success, check whether a password was entered and inspect the journal for a match. |

### Failure history

1. **Immediate password prompt with release 1.** The config editor validated every individual change. Setting the first emitter threshold failed because the second was missing. Enabling authentication then failed too. A single save with both thresholds and the switch worked. Release 2 permits staging either value while disabled and still rejects enabling with an incomplete pair.
2. **Immediate prompt after fixing the config.** A live tmux `pamtester` process was in a systemd user unit. Its PID had no direct logind session even while KDE was active. The original local-session test rejected it before capture. Release 3 added the narrow test-only owner/display lookup and reason-specific skip logs. This cannot establish where a tmux client is attached. It is intentionally unavailable for sudo.
3. **Real login needs a different check.** During SDDM authentication the incoming user's session does not exist yet. The helper belongs to the system service and the greeter already has a local session. Release 4 verifies both. A terminal request labelled `sddm` must still fail.
4. **The earlier prototype worked differently.** The legacy Python service and the C++ score diagnostic do not exercise the same admission checks or emitter vote as the compiled PAM path. A successful score cannot rule out a configuration or session failure.

### Reading symptoms

| Symptom | Where to look |
| --- | --- |
| Password before “Looking for your face…” | First identify a sudo password prompt. Check the exact PAM service, module availability, SSH indicators and socket permissions. A silent PAM caller can suppress the message. |
| Journal says disabled by configuration | Check both switches and restart the daemon after changes. |
| Journal says no active local graphical session | Check the caller's service context, active seat and session type. For SDDM, use the real greeter. |
| Journal says lid closed or unreadable | Check the physical lid and available kernel lid state. |
| Wait of about four seconds followed by password | The deadline expired without enough positive votes. Check enrollment, camera, lighting and score separately. The timeout alone does not identify which signal failed. |
| `camera_unavailable`, `busy` or `rate_limited` | Check device access, other capture clients, competing requests and the failure window. |
| `model_mismatch`, `template_corrupt` or `template_io` | Verify the installed models, original key and file permissions. Preserve existing files while diagnosing. |
| Service inactive after a period of no use | Expected with socket activation. Check `faceidd.socket` first. |

## Verification and remaining work

| Area | Evidence and limit |
| --- | --- |
| Hardware | Syntek 174f:11b3, GREY 640 × 360 at 15.0 fps. In 30 frames, 15 were lit, 14 unlit and one unknown. First confirmed lit frame took 387–388 ms after idle and 295 ms on immediate reopen. Stream shutdown and reopening worked. The cold 300 ms goal remains open. |
| Python | Added five-pose guidance and timed score-only sessions for genuine, impostor, print and screen labels. [Evaluation instructions](../prototype/README.md) cover rolling thresholds and per-attempt reporting. No new false accept, reject or presentation-attack rates were established. |
| C++ | 16 tests passed in debug with sanitizers and in release. The five added tests cover voting, expiry, spoof handling, deadlines, IPC, storage and model loading. The model-dependent test skips if the local weights are absent. Clang-tidy reported advisory warnings. |
| Daemon | Private Unix socket tests exercised CLI operations, config staging, disabled authentication, missing camera and empty enrollment. The optional desktop test reached the empty store for its owner and denied a different account, sudo and a terminal claiming SDDM. |
| PAM | Private Linux-PAM fixtures exercised split replies, malformed and duplicate fields, untrusted peers, remote skipping, missing daemon and fallback. A root-mapped namespace exercised a trusted mock reply. Two real matches were recorded on release 3. A successful password fallback on the laptop still needs confirmation. |
| Packaging | Local package checks, systemd unit verification and private socket activation passed. The installed release and model hashes were rechecked for this handoff. A clean Arch VM installation and TPM provisioning remain open. |
| SDDM | A one-off simulation covered active greeter, wrong unit, missing seat, wrong owner, wrong class, text session, remote session and inactive session. The patch applied to a copy, refused a second application and rolled back byte for byte. The operator later confirmed real face login. Password fallback remains unverified. |

Repeat the software checks with the [debug, release and integration commands](integration/README.md#local-build-checks). The [tests index](../tests/README.md) explains the fixtures. A fresh clone needs model files to exercise the full local integration suite. The checked-in CI workflow runs formatting, debug compilation and CTest. It does not simulate the laptop or perform a live login.

**Remaining verification.** Confirm password access with the camera covered at both SDDM and the KDE lock screen. Check existing PAM configuration before applying any patch. Keep an attended root recovery shell open on another console while testing the greeter. See [SDDM testing](integration/arch-sddm.md#4-enable-the-sddm-login-screen) and [rollback](integration/arch-sddm.md#5-recovery). The patch repeats the Arch shell, nologin, lockout and environment checks before the face module. A successful face return skips the password stack's failure-counter reset and password-based wallet unlocking. An empty submission that falls through may count as a failed password.

The deployment remains experimental. Wider hardware and user coverage, measured spoof resistance, Python/C++ score comparisons, KDE password fallback verification, other display managers, credential provisioning, distribution licensing and publishing remain open. See [the phase table](status.md) for the broader backlog.

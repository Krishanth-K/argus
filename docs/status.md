# Status

[Implementation handoff](HANDOFF.md) · [Arch install and recovery](integration/arch-sddm.md)

## Open KDE lock-screen issues · Phase 6

The goal is one automatic face attempt after wake, no unlock on the way into sleep, and a quiet pause after a failed attempt. Keep Password available throughout. Leave SDDM, terminal authentication and graphical privilege prompts unchanged.

Check off each item separately after the corresponding live test passes on the laptop. Record the package version, test date and result beside the item. A build or simulated test alone leaves the item open.

- [ ] **1. Keep the desktop locked through suspend.** Preserve the current Password-first workaround until the automatic path is verified. Use the pre-suspend match recorded below as the regression case. On sleep preparation, cancel any capture, invalidate pending results and block new attempts. Check for stale replies at the lock screen as well as before the daemon returns a match. If the sleep state is uncertain or suspend is cancelled, stay locked. Test with the enrolled face visible during suspend, including a request already in progress. Wake with the camera covered and verify that the desktop remains locked.
- [ ] **2. Stop repeated failure messages and add a cooldown after the first miss.** Compare the timestamps of Plasma retries, PAM results and camera starts. Plasma's installed lock screen can restart authentication on failure and on a timer. The daemon currently limits accumulated failures over a minute. An immediate rejection can still trigger another visible failure. Identify which component can pause retries without blocking Password. After one unsuccessful attempt, close the camera, show one message and suppress repeat requests until the pause ends. Start with a proposed five-second pause. Require fresh local activity or an explicit retry after the pause so an idle screen cannot loop. Preserve the existing attempt limit. Test a covered camera, a missing camera and a rate-limited request. Leave the screen idle for a minute, verify no repeated messages or camera starts, and check that Password works during the pause.
- [ ] **3. Start Face automatically after a real wake.** First confirm which Plasma 6.8 interfaces can select Face for one unlock and cancel the attempt when switching to Password. Use a confirmed sleep/resume cycle and an active, locked local session. Do not treat a new lock screen, a cancelled suspend or the last selected method as proof of a wake. Start one fresh capture when the display wakes, with no Face button press. Coalesce duplicate wake events. If the attempt fails, follow item 2. Test repeated sleep cycles, lid reopen, manual lock while looking at the screen, switching to Password and suspending again mid-attempt. Verify that each wake starts at most one automatic attempt and that only fresh post-wake frames can unlock.

**0.1.0-7 implementation.** Items 1 and 3 are packaged for attended testing. The daemon checks for sleep transitions between camera frames and rechecks the lid and local session before accepting a result. The optional Plasma patch starts Face once when the user's wake monitor confirms a successful suspend. The 17 debug tests, six wake tests and an offscreen D-Bus handoff passed. A real suspend and unlock with this package are still pending. Item 2 remains open for manually selected Face. See the [upgrade, laptop checks and rollback](integration/kde-lockscreen.md#upgrade-an-existing-working-kde-setup-to-010-7).

Down Arrow switching was verified on the reference laptop. During sleep preparation Plasma selected Password and logind waited for KWin before entering suspend. The automatic wake option still needs a live check. See the [KDE keyboard and reset commands](integration/kde-lockscreen.md#keyboard-switch-and-reset-on-plasma-681).

## PAM readiness

**Experimental build. Production login is gated on the live validation in [the integration guide](integration/README.md).** The default configuration leaves PAM face authentication disabled.

| Phase | Implemented | Open verification or scope |
| --- | --- | --- |
| 0 · Hardware | Syntek IR capture and automatic strobe confirmed | First lit frame exceeds the 300 ms target after idle |
| 1 · Prototype | Guided sampling, pose gate, emitter metrics, score-only session recording, threshold evaluation | Genuine, impostor, printed-photo and replay sessions, production thresholds and attempt-level error rates |
| 2 · C++ core | V4L2 GREY capture and discovery, YuNet/SFace pipeline, encrypted templates, decision policy | Genuine-face golden results and Python/C++ score parity, additional camera formats and emitter controls |
| 3 · Daemon and CLI | Socket activation, guided enrollment, encrypted state, diagnostics and live matching on the reference laptop | Further hardware and participant coverage |
| 4 · PAM | C module, bounded authenticated IPC, remote checks, fallback fixture and installed test matches | Covered-camera password fallback on the laptop |
| 5 · Liveness | Adjacent-frame emitter comparison and required per-frame evidence | Presentation-attack resistance and genuine rejection rate on the laptop |
| 6 · Desktop | Confirmed SDDM login and KDE Plasma 6.8.1 Wayland unlock | Covered-camera password tests and additional desktop environments |
| 7 · Packaging | Local Arch recipe, hardened systemd units, model fetch, key-file and systemd credential paths, GPL-3.0-or-later license | Fresh Arch VM installation, TPM sealing on the target and upstream package release |
| 8 · Stretch | Tracked in the plan | GUI, D-Bus, GPU, additional distros and emitter database |

Work spans PLAN §10 A–F. See the [reference camera measurements](hardware.md#c-camera-check) and [rollout decision](adr/0004-pam-rollout-and-template-keys.md).

## Phase 4 · Isolated PAM test

On the reference KDE desktop, logind reported no session for a live `pamtester` launched from tmux. The daemon rejected the request before capture. For `faceid-test` only, a caller in a user unit without a session can now use its owner's active local display when the owner matches the requested account. This cannot establish where a tmux client is connected.

The private-socket regression reproduced the rejection and then reached the empty template store after the fix. A different account and an enabled `sudo` service were both rejected from the same user scope. With package 0.1.0-3, the installed daemon completed successful matches. The emitter limits of 1.0 each are trial values without measured spoof resistance.

## Phase 6 · SDDM

Package 0.1.0-4 adds an opt-in [SDDM greeter check](adr/0005-sddm.md). Debug and release suites passed. A desktop caller claiming the SDDM service was denied. Simulated login records covered an active greeter, wrong unit, missing seat, wrong owner, wrong session class, text session, remote session and inactive session. The [Arch guide](integration/arch-sddm.md) patch and rollback were checked on a copy of the host file. Live SDDM face login was confirmed. Password fallback remains unverified.

Release 4 recorded a timeout before SDDM activation. The daemon journal cannot establish whether the password stack succeeded afterward. The two earlier matches were on release 3.

## Phase 6 · KDE Plasma lock screen

Package 0.1.0-5 adds a [separate screen unlock option](integration/kde-lockscreen.md) for the observed Arch Plasma 6.8.1 Wayland setup. Both socket orders and the original single-socket path passed isolated activation tests. The KDE socket denied management, diagnostics, other accounts and a terminal claiming to be the worker. The private PAM fixture covered mock match, timeout and absent daemon. Debug and release tests passed. The operator confirmed successful live KDE face unlock. Password selection with the camera covered has yet to be confirmed.

Two setup steps proved essential. Stop the daemon before starting the additional socket. Enable `Face=true` under `[Authenticators]` in the user's `kscreenlockerrc`. Before that change, the journal showed only Regular authentication. Afterward it showed Face. The test period included both successful matches and a timeout. These observations are not a controlled accuracy study.

The operator wants [login and screen unlock only](integration/kde-lockscreen.md#where-face-authentication-applies). Keep face approval disabled for terminal commands and graphical privilege elevation.

## Verification

- Debug with ASan, UBSan and leak detection, and release with hardening. All 16 unit tests passed in both builds.
- The daemon and CLI passed the private-socket test with the checksummed models. The systemd units passed syntax verification, and socket activation passed with `systemd-socket-activate` in a private mount namespace.
- The built PAM module passed the isolated response and password-fallback fixture both as an ordinary user and in a root-mapped user namespace. The fixture exercises a mock reply. It does not establish biometric acceptance.
- `makepkg` built the local archive and ran its software checks. The archive carries a test PAM sample under `/usr/share/faceid/pam.d`. No package was installed on the host.
- The final IR check measured 15.0 fps with both emitter states. First confirmed lit frame after idle took 388 ms.
- Python checks passed on the changed scripts. Clang-tidy completed with advisory warnings. The TPM was detected, but `/dev/tpmrm0` was inaccessible to the test user. A fresh Arch VM, live biometric evaluation, TPM provisioning and individual desktop services remain unverified.

## Phase 6 · Unlock before suspend

A previous build remembered Face and accepted a match between sleep preparation and kernel suspend. The desktop was already unlocked on resume. Pinning Password as the initial method addresses that sequence.

The desktop state now pins Regular as the starting method, with the Face button enabled. A KConfig test against a temporary file confirmed the preference survives a simulated write of Face. Release 0.1.0-6 adds daemon-side checks before capture and match delivery. Live logind reported awake. Debug and release suites passed 17 tests, including missing sleep state and a simulated suspend across an attempt. [Physical suspend and resume verification](integration/kde-lockscreen.md#verify-suspend-and-resume) remains open.

## Bright-lighting IR strobe fix (branch `fix/relative-ir-strobe`)

In brighter ambient lighting on 2026-12-30, `camera_probe.py` confirmed the emitter was still strobing (`mean 32.5`, range `20.9..41.5`, `strobe 1.00`), while the hardcoded `kUnlitMean = 2` cutoff rejected every frame as unknown. Replaced it with a relative alternating-delta classifier (`IrStrobeClassifier`, delta `>= 8.0`), added client disconnect polling and count-only failure logs to `enroll` (returning `no_strobe` if no lit frames arrive), and added brightness range/delta output to `faceid doctor --camera`. Live re-test in both dark and bright lighting (and confirming `emitter_signal` thresholds under ambient IR) is pending after installing the rebuilt package.

## Phase 7 · Contributor and security reporting (workstream F)

The [contributor guide](../CONTRIBUTING.md) covers code ownership and hardware reports. Use the [security policy](../SECURITY.md) for private vulnerability reports. The [release procedure](releasing.md) covers enabling that channel in the public repository.

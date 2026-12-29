# PAM and desktop readiness

For repeatable local setup, see [Arch Linux and SDDM](arch-sddm.md). It covers the package build, existing enrollments, isolated PAM test, login changes and rollback.

The default build supports camera checks, enrollment and score diagnostics. Before using face authentication in a PAM stack, validate real faces and presentation attacks on the target machine and complete the isolated PAM test below.

## Local build checks

```sh
cmake --preset debug && cmake --build --preset debug && ctest --preset debug
cmake --preset release && cmake --build --preset release && ctest --preset release
python3 -B tests/integration/test_daemon.py build/release/src/faceidd/faceidd \
    build/release/src/cli/faceid models
unshare -Ur python3 -B tests/integration/test_pam.py build/release/pam/pam_faceid.so
```

The PAM fixture uses `pam_start_confdir` and a temporary Unix socket. The user namespace allows testing replies from a UID 0 fixture. Running the fixture outside the namespace as an ordinary user checks that the module rejects an unprivileged peer. [Linux-PAM application API](https://man7.org/linux/man-pages/man3/pam_start.3.html)

## Hardware and liveness

1. Run `faceid doctor --camera` and confirm both emitter states appear. Repeat after the camera has been idle.
2. Collect local IR sessions with a consenting enrolled user, consenting impostors, printed photos, and phone and monitor presentations. Include a range of light, distance, pose and eyewear conditions.
3. Use the [score-only evaluation harness](../../prototype/README.md) to evaluate a threshold and voting rule. Keep separate sessions for choosing and verifying thresholds. Record attempt counts, false rejects, false accepts and presentation accepts. Require an adequate held-out set for the rates in [the plan](../PLAN.md#8-performance-targets).
4. Repeat the genuine and presentation tests through the installed C++ stack on the target device. The emitter measurements alone establish a brightness response. The evaluation must establish whether that response distinguishes real faces from prints on this camera.

## Stage the isolated test

The local Arch package provides the binaries, model fetcher, units, default configuration and test sample. Follow the [separate build directory instructions](arch-sddm.md#1-build-or-upgrade) to avoid a collision with the project's `src/` directory. A fresh install leaves face authentication disabled.

For a test deployment on an isolated Arch system, fetch the model weights, initialize the private key once, and enable the socket:

```sh
sudo faceid models fetch
sudo faceidd --init-key /etc/faceid/key
sudo systemctl enable --now faceidd.socket
sudo faceid doctor
sudo faceid enroll --user "$USER"
sudo faceid test --user "$USER"
```

Once the live evaluation passes, record the measured thresholds in `/etc/faceid/config.toml`, enable authentication for `faceid-test` only, and restart the daemon. Keep a root recovery shell open. Install the sample as `/etc/pam.d/faceid-test` and run the command below. Verify genuine acceptance, password fallback when a face is rejected or the camera is unavailable, and remote-session skipping. To check daemon failure, stop both the socket and service so a new request cannot reactivate the daemon.

The test socket requires root. From a local desktop terminal run `sudo pamtester faceid-test "$USER" authenticate`. A password prompt from sudo itself can appear before PAM starts the test. For immediate fallback, check `journalctl -b -u faceidd.service -n 15` for the skipped check.

Some terminals and tmux run as [systemd user units](https://www.freedesktop.org/software/systemd/man/262/sd_pid_get_session.html) outside the login session. Only `faceid-test` may use the matching account owner's active local graphical display in that case. A desktop session alone cannot prove where a tmux client is attached. Keep this service isolated. To exercise this path with an empty temporary store from such a terminal, append `--desktop-scope` to the daemon integration command above.

## Desktop targets

Validate one service at a time, starting with `sudo` on the isolated system. Keep a root recovery shell open and leave the existing password stack in place. The face module uses `auth sufficient pam_faceid.so`. Remove that line from the service to roll it back. Stopping `faceidd.socket` and `faceidd.service` immediately disables face authentication.

On the reference laptop the installed candidate services include `sddm`, KDE's `kde` lock-screen service, and `polkit-1`. Verify each caller's logind session and its password fallback in the isolated system. SDDM's greeter context can differ from an already logged-in desktop session. For GDM, greetd, hyprlock, swaylock and other targets, identify the PAM service from the installed package and use the same procedure. Keep the shared `system-auth` and account/session stacks as shipped.

## TPM-backed template key

The default template key is a mode-0600 file. For a TPM-backed installation, use systemd's encrypted credentials and add `LoadCredentialEncrypted=faceid.key:/etc/faceid/faceid.key.cred` to the daemon's service drop-in. Create the encrypted credential from the existing 32-byte key with `systemd-creds encrypt --with-key=tpm2 --name=faceid.key`. Set `paths.tpm_credential = true`, reload systemd and test the isolated installation with the sealed credential before retiring the plaintext copy. Preserve a recovery copy in secure storage until the TPM workflow has been tested across a reboot. [systemd-creds documentation](https://www.freedesktop.org/software/systemd/man/latest/systemd-creds.html)

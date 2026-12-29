# Arch Linux face login with SDDM

This procedure was tested with the Syntek IR camera, Arch SDDM 0.21.0-7 and seat0. It configures the graphical login screen. For an existing Plasma session, use the [KDE screen unlock guide](kde-lockscreen.md). The reference system completed face login. The covered-camera password test remains an individual rollout requirement. Trial emitter settings below need evaluation on each camera.

## 1. Build or upgrade

Run from the project root as your normal user. Install Arch's `base-devel` first if needed. The recipe lists its remaining build dependencies. You also need `pamtester` for the isolated test. On the reference system it was installed separately.

```sh
mkdir -p build/arch
BUILDDIR="$PWD/build/arch" PKGDEST="$PWD/build/arch" makepkg -s
sudo pacman -U ./build/arch/faceid-0.1.0-7-x86_64.pkg.tar.zst
sudo systemctl daemon-reload
```

Use the main package filename printed by `makepkg --packagelist` with the same environment if the version changes. Use `makepkg -sf` to rebuild the same version. Keep `BUILDDIR` at `$PWD/build/arch` so packaging work stays separate from the project's `src/` directory. A clean makepkg build in the checkout root with its default paths can delete that directory.

**Upgrading an enrolled laptop** — Keep your key, templates and config. Run `sudo systemctl restart faceidd.service` and continue at step 3. If the test service already exists you can skip copying it.

## 2. First installation only

If your IR node differs from the package default, set it before starting the socket or enrolling. For example, run `sudo faceid config set camera.ir_device '"/dev/video4"'` for a device verified at that path. Restart the daemon if it already loaded the old configuration.

```sh
sudo faceid models fetch
sudo test -f /etc/faceid/key || sudo faceidd --init-key /etc/faceid/key
sudo systemctl enable --now faceidd.socket
sudo faceid doctor
sudo faceid enroll --user "$USER"
sudo faceid test --user "$USER"
```

Follow the pose prompts. The final command measures similarity and never grants a login. A diagnostic score can appear as `result=no_match` in the journal. Keep the original key if restoring templates.

To reproduce the reference laptop's trial settings, apply these commands with authentication initially disabled. The IR threshold is 0.70 and two of three frames must pass. The emitter strobes automatically, so leave `emitter.enabled` false.

```sh
sudo faceid config set thresholds.min_emitter_delta 1.0
sudo faceid config set thresholds.min_emitter_deviation 1.0
sudo faceid config set services.faceid-test true
sudo faceid config set auth.enabled true
sudo systemctl restart faceidd.service
```

## 3. Test face and password first

Keep a recovery shell open. In a local desktop terminal run the following as your usual user. The daemon socket accepts root clients only, so sudo itself may ask for your password first.

```sh
sudo install -m 0644 /usr/share/faceid/pam.d/faceid-test /etc/pam.d/faceid-test
sudo -v
sudo pamtester faceid-test "$USER" authenticate
sudo journalctl -b -u faceidd.service -n 12 --no-pager
```

Look at the camera. Expect success without a PAM password prompt and `result=match` in the journal. Run the same pamtester command again with the IR camera covered. Enter your password when prompted and confirm success. Stop here if either test fails.

## 4. Enable the SDDM login screen

If `sudo faceid config get services.sddm` returns true and `grep pam_faceid /etc/pam.d/sddm` already shows the sufficient module, skip the patch commands and preserve the original backup.

Save your work. Press Ctrl+Alt+F3, log in with your password and run `sudo -i`. Leave this root shell open and attended for recovery. Return to KDE with Ctrl+Alt+F1 on the reference laptop. Use a regular KDE terminal in the repository for the commands below.

Review [the patch](../../dist/pam.d/sddm.patch). It repeats Arch's shell, nologin, lockout and environment checks before `auth sufficient pam_faceid.so`. A match ends the authentication stack immediately. Existing account and session checks still run. A miss continues through the original `system-login` password stack. Face success skips password-based keyring unlocking and the password stack's `pam_faillock.so authsucc` reset. [PAM control flags](https://man.archlinux.org/man/pam.d.5.en) and [failure counters](https://man7.org/linux/man-pages/man8/pam_faillock.8.html) explain the behavior.

Check the installed stack before applying. If it has extra authentication requirements, preserve them before any face success. Never put the face line alone above `system-login`. Leave `system-auth`, `sddm-greeter` and `sddm-autologin` unchanged.

```sh
cat /etc/pam.d/{sddm,system-login,system-auth}
sudo patch --dry-run --forward --fuzz=0 /etc/pam.d/sddm < dist/pam.d/sddm.patch &&
sudo install -m 0600 /etc/pam.d/sddm /root/sddm.pam.before-faceid &&
sudo faceid config set services.sddm true &&
sudo systemctl restart faceidd.service &&
sudo patch --forward --fuzz=0 /etc/pam.d/sddm < dist/pam.d/sddm.patch
```

If the patch check fails, inspect the current file. Do not force the patch. The backup is for this installation. Before testing, compare it against the changed file with `sudo diff -u /root/sddm.pam.before-faceid /etc/pam.d/sddm`. Only the six additions in the patch should appear.

Log out normally. Do not restart SDDM from the desktop. At SDDM select your account and submit with the password field empty once if the theme permits. The camera starts when SDDM starts authentication. If that attempt fails, type the real password on the next attempt. Avoid repeated empty submissions because they may count as failed passwords. Verify password login with the camera covered. Once both paths work, return to F3 and exit both the root and user shells.

## 5. Recovery

If login fails, return to the F3 root shell and run these commands. Reopen the greeter on the original VT and use your password.

```sh
install -m 0644 /root/sddm.pam.before-faceid /etc/pam.d/sddm
faceid config set services.sddm false
systemctl restart faceidd.service
```

For later removal after system updates, review the diff and remove just the face block, preserving any new vendor changes.

## Troubleshooting

- For immediate password fallback, inspect `sudo journalctl -b -u faceidd.service -n 25 --no-pager`. Check `sudo faceid doctor`, the per-service flag, and the lid. The daemon exits when idle and the socket starts it again.
- A terminal calling `pamtester sddm` cannot simulate the greeter. The daemon checks the caller's system unit and the active SDDM greeter on seat0. See [ADR 0005](../adr/0005-sddm.md).
- A four-second wait means the attempt may have reached capture. Check `sudo faceid list --user "$USER"`, then measure a score with `sudo faceid test --user "$USER"`. Run `faceid doctor --camera` when the camera is idle.

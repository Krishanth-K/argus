# KDE Plasma 6.8 screen unlock on Arch

KScreenLocker controls a running Plasma session after a manual lock, idle lock or suspend. This guide targets one enrolled local Wayland account. Manual Face and Down Arrow were tested on Arch Plasma 6.8.1. Automatic Face after a successful suspend requires the optional wake monitor and a live check on your system.

## Where face authentication applies

The reference laptop uses face recognition for session access. Keep separate approval for actions that grant administrative privileges. A match verifies the face in front of the camera. It cannot tell whether the person reviewed a command or meant to authorize it.

| Service | Reference setup |
| --- | --- |
| `sddm` | Enabled for graphical login. |
| `kde-face` | Enabled for Plasma screen unlock. The regular `kde` password method stays separate. |
| `faceid-test` | Enabled for isolated tests. A successful test grants no sudo ticket. Any sudo prompt used to launch pamtester is separate. |
| `sudo`, `su`, `polkit-1` | No face module in these PAM authentication paths. The daemon explicitly disables sudo and polkit and denies unlisted services such as su. |

Keep `pam_faceid.so` out of shared stacks such as `system-auth`, `system-login` and `system-local-login`. Avoid adding it to privilege prompts as a sufficient module. A [successful sufficient module](https://man.archlinux.org/man/pam.d.5.en) can finish authentication immediately. For other desktops, evaluate a dedicated lock-screen or greeter service individually. The KDE worker checks are specific to this installation.

A command can still run without prompting if sudo has a valid cached credential or a [NOPASSWD rule](https://man.archlinux.org/man/sudoers.5.en). Use [`sudo -k`](https://man.archlinux.org/man/sudo.8.en) after administrative work to invalidate the current cached credential. This leaves passwordless policy rules unchanged.

## Keyboard switch and reset on Plasma 6.8.1

From the repository root, run these commands in your normal Plasma terminal with the recovery shell described below available. Each command checks the installed lock screen against the supported versions. To restore the vendor UI and disable the automatic wake monitor, run:

```sh
./tools/kde-lockscreen reset
```

To add the Down Arrow switch, run:

```sh
./tools/kde-lockscreen keyboard
```

On the next Meta+L lock, press Down Arrow to select Face. Cover the camera and press Down Arrow again to return keyboard focus to Password. Switching clears a partially entered password. Tab retains normal focus navigation. The shortcut is provided by the KDE screen locker used by the running desktop. Mouse selection still works.

After installing release 7 and verifying Password and the suspend checks below, you can also enable automatic wake with `./tools/kde-lockscreen wake`. Both options can be enabled in either order. A Plasma package update may replace the modified file.

## Upgrade an existing working KDE setup to 0.1.0-7

Keep the immutable Password preference described below. Save work and keep an attended recovery shell open on Ctrl+Alt+F3. Run the following from your normal Plasma terminal. This upgrades the daemon's suspend checks.

```sh
sudo pacman -U ./build/arch/faceid-0.1.0-7-x86_64.pkg.tar.zst &&
sudo systemctl daemon-reload &&
sudo systemctl restart faceidd.service &&
sudo pamtester faceid-test "$USER" authenticate
```

Before enabling automatic wake, suspend once with your face visible. Cover the camera before waking. Verify you see the locked desktop and can use Password.

### Enable automatic Face after wake on Plasma 6.8.1

The optional patch changes the packaged Plasma lock screen for users of this desktop shell. Only accounts running the wake monitor can receive a wake offer. A Plasma upgrade can replace the patched file. The checksum below restricts this procedure to the original file on the reference laptop. If the check fails, stop and keep the manual Face option. These commands assume the working KDE Face setup described below.

```sh
ui=/usr/share/plasma/shells/org.kde.plasma.desktop/contents/lockscreen/LockScreenUi.qml
wake_patch=/usr/share/faceid/kde/plasma-6.8.1.patch
/usr/bin/python -I -B -c 'import dbus, gi' &&
printf '%s  %s\n' 683bdafa0e1d143fbf5b9b80f6e4b07afa494ec77d2b7f93a0d467a66e5c62e1 "$ui" | sha256sum --check &&
patch --dry-run --forward --fuzz=0 "$ui" < "$wake_patch" &&
sudo patch --forward --fuzz=0 "$ui" < "$wake_patch" &&
systemctl --user daemon-reload &&
systemctl --user enable --now faceid-wake.service &&
systemctl --user is-active faceid-wake.service
```

If the import fails, install the two optional dependencies with `sudo pacman -S --needed python-dbus python-gobject`, then repeat the block. Keep the recovery shell until all three checks pass.

1. Press Meta+L while looking at the laptop. Expect Password and a quiet camera. Unlock with Password.
2. Suspend while looking at the laptop. Cover the camera before waking. Expect a locked screen, one automatic Face attempt, then Password. Repeat with a manual Face attempt already running when suspend begins.
3. Suspend again and wake with the camera uncovered. Expect one fresh Face attempt and an unlock without touching the Face button. Repeat with the lid. A cancelled suspend should leave the screen locked with Password available.

To inspect a failure, run `journalctl --user -b -u faceid-wake.service` and `sudo journalctl -b -u faceidd.service` and compare timestamps around suspend and wake. A missing sleep event, unreadable suspend counter or unavailable locked session makes the monitor skip Face.

### Undo automatic wake

From your Plasma terminal, disable the user service. Reverse the patch only if the dry run succeeds on the same version. If Plasma already restored the vendor file in an upgrade, leave that file in place.

```sh
systemctl --user disable --now faceid-wake.service
ui=/usr/share/plasma/shells/org.kde.plasma.desktop/contents/lockscreen/LockScreenUi.qml
wake_patch=/usr/share/faceid/kde/plasma-6.8.1.patch
patch --dry-run --force -R --fuzz=0 "$ui" < "$wake_patch" &&
sudo patch --force -R --fuzz=0 "$ui" < "$wake_patch"
```

## Install and test on a new setup

Keep a separate attended recovery shell open on a text console while testing. Press Ctrl+Alt+F3, log in and run `sudo -i`. Switch back to your desktop, normally Ctrl+Alt+F1 here. Run these commands in your normal desktop terminal from the repository root. To rebuild the package see [the Arch guide](arch-sddm.md#1-build-or-upgrade).

```sh
sudo pacman -U ./build/arch/faceid-0.1.0-7-x86_64.pkg.tar.zst
sudo systemctl daemon-reload
sudo systemctl restart faceidd.service
sudo pamtester faceid-test "$USER" authenticate
```

Check for a real match before continuing. Repeat with the camera covered and verify password access. The commands below assume no existing `/etc/pam.d/kde-face` or vendor `/usr/lib/pam.d/kde-face`. Stop if either already exists. Avoid overriding a different provider.

```sh
test ! -e /etc/pam.d/kde-face &&
test ! -e /usr/lib/pam.d/kde-face &&
sudo faceid config set services.kde-face true &&
sudo systemctl stop faceidd.service &&
sudo systemctl enable --now "faceidd-kde@$USER.socket" &&
sudo systemctl start faceidd.service &&
sudo install -m 0644 /usr/share/faceid/pam.d/kde-face /etc/pam.d/kde-face
```

## Start each lock on Password

Plasma remembers the last successful method. On this laptop it started Face as part of locking for suspend, recognized the user and left the desktop unlocked before the kernel entered sleep. Use a deliberate Face selection for every unlock.

In the desktop user's `~/.local/state/kscreenlockerrc`, set the following under the existing Greeter group, replacing any plain `Authenticator=` line. Preserve other entries. This is the state file, separate from the config file that shows the button.

```ini
[Greeter]
Authenticator[$i]=Regular
```

The KConfig immutable marker keeps the saved starting method on Password even after using Face. To undo this preference, remove the marker and leave `Authenticator=Regular`. Plasma may then remember Face again. To disable KDE face unlock entirely, use the rollback below.

Release 6 also checks logind's [PreparingForSleep](https://man.archlinux.org/man/org.freedesktop.login1.5.en) before KDE capture and before accepting a match. Unknown sleep state denies the face method. A shift of 10 ms or more between the suspend-inclusive and monotonic clocks discards an attempt that may span sleep. This check cannot retract a match already delivered to Plasma.

## Show the Face button

Plasma 6.8 also requires a [per-user authenticator setting](https://github.com/archledger/plasma-fusion/blob/main/docs/parts/lockscreen.md). Run this as the desktop user without sudo, including if you already installed the PAM sample. The second command should print `true`.

```sh
kwriteconfig6 --file kscreenlockerrc --group Authenticators --key Face --type bool true
kreadconfig6 --file kscreenlockerrc --group Authenticators --key Face
```

Save your work. Lock with Meta+L, reveal the unlock controls and click the **Face** icon. Look at the IR camera. Pressing Enter in the password field submits a password attempt. Check that locking behaves as expected and test the **Password** option separately with the camera covered. A face failure denies only the face method. Switch to Password manually if needed. Close the recovery shell and log out of the text console after testing.

## Verify suspend and resume

Save work and keep the laptop attended. Lock once, select Face and unlock. Lock again with your face still visible. With the manual setup it should start on Password and stay locked with the camera off. Then suspend from the desktop while looking at the laptop. Wake it with the camera covered. Confirm that the desktop remains locked. Uncover the camera and verify that only choosing Face starts recognition. If either test fails, disable the Face option below and use Password until resolved.

## Diagnostics

If the journal reports `Socket service faceidd.service already active, refusing`, systemd enabled the socket but could not attach it to the running daemon. If you already installed the PAM sample, leave it in place and run the following in your usual desktop terminal. The original socket stays enabled.

```sh
sudo systemctl stop faceidd.service &&
sudo systemctl start "faceidd-kde@$USER.socket" &&
sudo systemctl start faceidd.service
```

```sh
systemctl is-active "faceidd-kde@$USER.socket"
stat -c '%U %a %n' /run/faceid/kde.sock /run/faceid/faceid.sock
sudo journalctl -b -u faceidd.service -n 25 --no-pager
```

Expect the desktop user and mode 600 on `kde.sock`, root and mode 600 on `faceid.sock`. The worker must run from `/usr/lib/kscreenlocker_worker` under `plasma-kwin_wayland.service`. A terminal running `pamtester kde-face` will be refused. Do not change permissions on the management socket. [ADR 0006](../adr/0006-kde-lockscreen.md) explains these checks.

## Roll back

To hide the Face button, run this in the desktop user's terminal without sudo.

```sh
kwriteconfig6 --file kscreenlockerrc --group Authenticators --key Face --type bool false
```

If you installed the new sample above, use these commands from your normal account. From the F3 root shell omit sudo and replace `$USER` with your desktop username. Moving the PAM file takes effect on the next worker start.

```sh
sudo mv /etc/pam.d/kde-face /root/kde-face.disabled
sudo faceid config set services.kde-face false
sudo systemctl disable --now "faceidd-kde@$USER.socket"
sudo systemctl restart faceidd.service
```

This leaves SDDM, the standard password path and your enrollment intact.

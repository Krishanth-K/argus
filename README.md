# Argus

Argus provides experimental face authentication for Linux laptops with an infrared camera. A local daemon captures IR frames, compares them with encrypted enrollment templates and answers a small PAM module. The reference setup supports SDDM login and KDE Plasma screen unlock. Installing the package leaves face authentication disabled until you configure an individual service.

> **Naming note:** The project is named **Argus** (repository: `Krishanth-K/argus`). Existing binary, package, systemd unit, config path, and protocol names currently still use `faceid`.

## Will it work on my machine?

| Component | Tested configuration | What to check on another machine |
| --- | --- | --- |
| Camera | Syntek USB `174f:11b3`, V4L2 GREY at 640 × 360, 15 fps, alternating illuminated and dark frames | The camera check must report both emitter states. A working webcam preview alone is insufficient. |
| Distribution | Arch Linux x86_64 with systemd and Linux-PAM | The build uses Linux interfaces. Packaging, PAM stack order and desktop worker checks require verification on each distribution. |
| Login | Arch SDDM on seat0 | Compare your PAM file with the documented patch and keep password recovery available. |
| Screen unlock | Plasma 6.8.1 on Wayland, one local desktop account | The optional keyboard and wake patches check the exact lock-screen file. Other Plasma builds need separate testing. |

Live face login, manual KDE unlock and Down Arrow switching were confirmed on the reference setup. Automatic Face after suspend still needs live verification. The provisional thresholds have no established false-accept rate or printed-photo resistance. See [test coverage and open issues](docs/status.md).

## Start with the camera

Run commands from the repository root. On Arch, the build uses `base-devel`, `cmake`, `ninja`, `gtest`, `pam`, `opencv`, `libsodium`, `pkgconf`, `tomlplusplus` and `systemd-libs`. The optional `v4l2-ctl` utility comes from `v4l-utils`.

```sh
cmake --preset release
cmake --build --preset release
v4l2-ctl --list-devices
v4l2-ctl --device /dev/video2 --list-formats-ext
build/release/src/cli/faceid doctor --camera /dev/video2
```

Replace `/dev/video2` with your IR capture node. Run the check as a user who can access that camera. It opens the stream briefly and reports timing and illuminated frame counts. You can do this before installing the daemon, downloading models or changing PAM. See the [reference hardware report](docs/hardware.md).

## Install and choose where to use Face

1. Follow the [Arch installation and enrollment guide](docs/integration/arch-sddm.md). It builds a local package, installs verified model weights, creates the template key and enrolls an account.
2. Complete the [camera evaluation and isolated PAM checks](docs/integration/README.md). Keep an attended root shell on another text console for recovery. Verify a face match and a password login with the camera covered before editing a real login service.
3. Enable [SDDM login](docs/integration/arch-sddm.md#4-enable-the-sddm-login-screen), [KDE screen unlock](docs/integration/kde-lockscreen.md), or both. Each guide includes rollback. The shared PAM stacks and privilege prompts are outside these installation procedures.

With the optional KDE integrations, an ordinary lock starts on Password. Down Arrow switches between Password and Face. After a confirmed system suspend, the optional wake monitor offers one automatic Face attempt. The [KDE guide](docs/integration/kde-lockscreen.md) includes the commands to enable each feature independently or restore the vendor UI.

## Development and reporting problems

```sh
cmake --preset debug && cmake --build --preset debug && ctest --preset debug
```

See the [contributor guide](CONTRIBUTING.md) for ownership, review commands and hardware reports. Use the [security policy](SECURITY.md) to report a suspected vulnerability privately.

The [architecture](docs/architecture.md), [test fixtures](tests/README.md) and [project plan](docs/PLAN.md) describe the implementation. The [handoff](docs/HANDOFF.md) records earlier design and rollout decisions.

## Licensing

The original source code in this repository is licensed under the GNU General Public License v3.0 or later (`GPL-3.0-or-later`). See [LICENSE](LICENSE) for the full text.

Model weights are downloaded separately, and third-party Plasma lock-screen patches under `dist/kde/` remain under their upstream `GPL-2.0-or-later` license. See the [model notices](models/README.md) and [third-party notices](docs/third-party.md). Maintainers can follow the [first public release procedure](docs/releasing.md).

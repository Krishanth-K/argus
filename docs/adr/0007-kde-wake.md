# 0007. Select Face once after a confirmed Plasma wake

Proposed for attended testing on the reference Plasma 6.8.1 Wayland session.

The greeter can appear after the resume notification. Store one offer in a per-user monitor for six seconds after the kernel suspend success counter advances by one across a pair of logind sleep signals. Check the same active local locked display again on claim. The monitor's only desktop method consumes this offer. The greeter selects its regular Face button and PAM performs a fresh authentication.

The daemon independently invalidates KDE captures on either sleep signal or a change in the difference between the boot and monotonic clocks. Failure to read the checks denies Face for that attempt. The greeter stops Face on sleep preparation and ignores success while it knows suspend is pending. Delivery ordering among the daemon, greeter and logind requires testing on the laptop.

## Files for Phase 6

- `src/faceidd/sleep_guard.hpp`, `sleep_guard.cpp` and `session.cpp` implement the daemon checks.
- `dist/kde/wake.py` and `dist/systemd/faceid-wake.service` provide the per-user monitor. `tests/integration/test_wake.py` covers its cycle rules.
- `dist/kde/FaceidWake.qml` requests a wake offer. `dist/kde/plasma-6.8.1.patch` connects the existing Plasma UI to that helper.
- `CMakeLists.txt` and `PKGBUILD` ship the optional components with release 7.
- `docs/integration/kde-lockscreen.md` contains installation, hardware checks and rollback. `docs/status.md` tracks acceptance.

The optional UI patch is specific to the packaged Plasma source. Leave the default saved authenticator on Password. See the [logind signal and property definitions](https://man.archlinux.org/man/org.freedesktop.login1.5.en).

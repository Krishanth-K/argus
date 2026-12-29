# 0006. Separate KDE face verification from privileged requests

- Status: accepted for experimental testing
- Date: 2026-12-28

## Context

Plasma 6.8.1 on the reference Arch laptop exposes a `kde-face` authenticator alongside the normal `kde` password service. The journal shows `/usr/lib/kscreenlocker_worker` running under the desktop user's UID in `plasma-kwin_wayland.service`. It has no direct logind session and cannot connect to the root-only management socket.

## Decision

Keep the existing root socket and add one optional [systemd socket](https://man.archlinux.org/man/systemd.socket.5.en) for a designated desktop account. The same daemon receives both descriptors and identifies each by its bound path. The existing protocol and C module remain unchanged. The desktop endpoint accepts only IR authentication for `kde-face` and the connecting UID's own account. It returns no score. The daemon checks the worker executable, owning user unit, owner UID, active local graphical display, lid, enrollment, rate limit and normal face policy.

The new PAM sample ends in `pam_deny.so`. This matters because a failed sufficient module is ignored and the prerequisite checks alone must never grant access. Plasma's separate password option stays in the vendor `kde` service.

## Consequences

Only one instance can own the fixed socket path. This deployment targets the observed Arch Wayland worker path and KWin unit. Other layouts need verification. The user can reach the new socket, so malformed or stalled requests can occupy the shared worker until the read deadline. A same-user process can influence its own session. The process checks limit accidental use and provide no guarantee against a compromised desktop. The privileged socket and management operations remain restricted.

See the [setup and rollback instructions](../integration/kde-lockscreen.md).

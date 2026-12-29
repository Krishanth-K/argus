# PAM module

AI agents and other contributors: **do not write code here.** You can review it and suggest changes in PRs.

`pam_faceid.c` builds as `pam_faceid.so`. The module checks the daemon's UID and exchanges one request and reply under a monotonic deadline. Its default socket is `/run/faceid/faceid.sock`. A trusted PAM service configuration can override it with `socket=/absolute/path` for isolated tests.

## What the module does
When sudo, polkit or a login screen authenticates someone, PAM calls my `pam_sm_authenticate`. What it has to do:
1. Find out **who** is logging in (`pam_get_user`) and **which service** is asking (`pam_get_item` with `PAM_SERVICE`).
2. Skip a nonempty `PAM_RHOST`, an SSH terminal or service, or `SSH_CONNECTION` in the PAM or process environment.
3. Parse module arguments (`argc`/`argv`), e.g. `timeout=4000`.
4. Tell the user what's happening: `pam_info(pamh, "Looking for your face...")`.
5. Connect to the nonblocking Unix socket and verify UID 0 through `SO_PEERCRED`. Use `poll` with one monotonic deadline for connection, writes and reads.
6. Send one line: `FACEID/1 AUTH user=... service=... timeout_ms=... require_ir=1\n`. It's always `1`: IR is required (ADR 0003).
7. Read one reply line (at most `FACEID_MAX_LINE` bytes) and find `result=...`.
8. Map the result to a return code (below), close the socket and return.

`pam_sm_setcred` returns `PAM_IGNORE`. See the [full request path](../docs/HANDOFF.md#one-authentication-attempt).

## Return codes
- `match` → `PAM_SUCCESS`
- `no_match`, `spoof_suspected` → `PAM_AUTH_ERR`
- `no_face`, `timeout` → `PAM_AUTH_ERR`
- `not_enrolled` → `PAM_IGNORE`
- `camera_unavailable`, `busy`, `error`, can't connect, garbage reply, anything unexpected → `PAM_AUTHINFO_UNAVAIL`

Because the module is always configured as `auth sufficient`, every non-success code just moves PAM on to the password prompt.

## Rules
- All constants come from `include/faceid/protocol.h`. Don't hardcode them.
- No dynamic allocation needed: fixed-size buffers and careful bounds checks.
- Never trust the reply: validate the magic, cap the length, and handle partial reads.
- Never block forever: always use timeouts.
- No crashes. This code runs inside sudo and the login screen.

## References
- `man 3 pam_sm_authenticate`, `man 3 pam_get_user`, `man 3 pam_get_item`, `man 3 pam_info`, `man 8 pam`
- *The Linux-PAM Module Writers' Guide* (linux-pam.org)
- Existing simple modules to read: `pam_nologin`, `pam_rootok` in the Linux-PAM source
- `man 7 unix` (Unix sockets), `man 7 socket` and `man 2 poll`

## Testing

Use the [isolated fixture and rollout guide](../docs/integration/README.md) for the module tests and the installed `faceid-test` service.

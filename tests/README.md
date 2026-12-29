# Tests

- `unit/` covers protocol parsing, embedding math, frame voting, IPC, encrypted storage and model loading. Run `ctest --preset debug` for ASan and UBSan, or `ctest --preset release`.
- `integration/test_pam.py` checks the compiled module against a private PAM service and socket. The fixture covers password fallback and rejection of an unprivileged peer. A user namespace also exercises the root-peer reply path.
- `integration/test_daemon.py` uses real model files and a temporary daemon socket and state directory. It exercises the CLI and verifies that unsafe configuration fails closed.
- The [hardware and PAM rollout guide](../docs/integration/README.md) records the remaining live tests.

For release 5, run the dual-socket test as a regular user on a machine with an existing `/run/faceid` directory, systemd tools and unprivileged user namespaces. This mounts a temporary filesystem only in the child namespace. The test uses its own key, empty store and nonexistent camera. It also checks that the original single-socket startup still works.

```sh
unshare --map-current-user --mount --keep-caps sh -c 'mount -t tmpfs -o mode=0700 tmpfs /run/faceid && python3 -B tests/integration/test_kde.py build/release/src/faceidd/faceidd models'
```

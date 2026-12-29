# 0002. Text line protocol for IPC

- Status: accepted
- Date: 2026-12-23

## Context
The PAM module is C, runs inside sudo and the login screens, and should have no dependencies beyond libc and libpam. JSON would need a parser in C.

## Decision
One request line and one or more reply lines over a Unix stream socket:
`FACEID/1 VERB key=value ...\n`, at most 1024 bytes. Keys are `[a-z_]+`; values contain no spaces, `=`, CR, LF or NUL. The full grammar and all constants are in `include/faceid/protocol.h`.

## Consequences
- The C side needs only fixed buffers, `strncmp` and `strchr`. The C++ side has `faceid::proto::format` and `parse` with tests, including injection tests (a username with spaces or newlines is rejected).
- Values can't carry free text. Errors use codes (`ERR code=...`), not messages.
- The version lives in the magic (`FACEID/1`). A breaking change means `FACEID/2` and a new ADR.

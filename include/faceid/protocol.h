/*
 * faceid IPC protocol, version 1: shared constants for C (pam_faceid) and C++.
 *
 * FROZEN CONTRACT: change only through an ADR (docs/adr/0002-text-line-protocol.md).
 *
 * Transport: Unix stream socket at FACEID_SOCKET_PATH, one request line and
 * one or more reply lines, each terminated by '\n' and at most
 * FACEID_MAX_LINE bytes long (newline included).
 *
 *   line   = magic SP verb *(SP key "=" value) LF
 *   magic  = "FACEID/1"
 *   key    = [a-z_]+
 *   value  = 1*(any byte except SP, "=", LF, CR, NUL)
 *
 * Requests (client -> daemon):
 *   FACEID/1 AUTH user=<name> service=<pam service> timeout_ms=<n> require_ir=<0|1>
 *     (IR is always required, ADR 0003: clients send 1, the daemon treats 0 as 1)
 *   FACEID/1 ENROLL user=<name> label=<label>
 *   FACEID/1 LIST user=<name>
 *   FACEID/1 REMOVE user=<name> [label=<label>]
 *   FACEID/1 STATUS
 *
 * Replies (daemon -> client):
 *   FACEID/1 OK <fields...>           final reply
 *   FACEID/1 ERR code=<error code>     final reply
 *   FACEID/1 PROGRESS <fields...>     zero or more before the final reply (ENROLL)
 *
 * AUTH reply:   FACEID/1 OK result=<FACEID_RESULT_*> [score=<float>] elapsed_ms=<n>
 * LIST reply:   FACEID/1 OK labels=<comma-separated labels, may be empty>
 */
#ifndef FACEID_PROTOCOL_H
#define FACEID_PROTOCOL_H

#define FACEID_PROTOCOL_VERSION 1
#define FACEID_MAGIC "FACEID/1"
#define FACEID_SOCKET_PATH "/run/faceid/faceid.sock"
#define FACEID_MAX_LINE 1024

/* Verbs */
#define FACEID_VERB_AUTH "AUTH"
#define FACEID_VERB_ENROLL "ENROLL"
#define FACEID_VERB_LIST "LIST"
#define FACEID_VERB_REMOVE "REMOVE"
#define FACEID_VERB_STATUS "STATUS"
#define FACEID_VERB_OK "OK"
#define FACEID_VERB_ERR "ERR"
#define FACEID_VERB_PROGRESS "PROGRESS"

/* AUTH results (value of the `result` field) */
#define FACEID_RESULT_MATCH "match"
#define FACEID_RESULT_NO_MATCH "no_match"
#define FACEID_RESULT_NO_FACE "no_face"
#define FACEID_RESULT_SPOOF_SUSPECTED "spoof_suspected"
#define FACEID_RESULT_TIMEOUT "timeout"
#define FACEID_RESULT_NOT_ENROLLED "not_enrolled"
#define FACEID_RESULT_CAMERA_UNAVAILABLE "camera_unavailable"
#define FACEID_RESULT_BUSY "busy"
#define FACEID_RESULT_ERROR "error"

#endif /* FACEID_PROTOCOL_H */

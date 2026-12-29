#define _GNU_SOURCE

#include <errno.h>
#include <poll.h>
#include <security/pam_ext.h>
#include <security/pam_modules.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include "faceid/protocol.h"

enum { DEFAULT_TIMEOUT_MS = 4000, MIN_TIMEOUT_MS = 250, MAX_TIMEOUT_MS = 10000 };

static int64_t monotonic_ms(void) {
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) {
        return -1;
    }
    return (int64_t)now.tv_sec * 1000 + (int64_t)now.tv_nsec / 1000000;
}

static int wait_socket(int fd, short events, int64_t deadline) {
    for (;;) {
        const int64_t now = monotonic_ms();
        if (now < 0 || now >= deadline) {
            return 0;
        }
        struct pollfd entry = {.fd = fd, .events = events, .revents = 0};
        const int ready = poll(&entry, 1, (int)(deadline - now));
        if (ready >= 0 || errno != EINTR) {
            return ready > 0 && (entry.revents & events) != 0;
        }
    }
}

static int valid_token(const char* text, size_t limit) {
    if (text == NULL || text[0] == '\0') {
        return 0;
    }
    const size_t size = strnlen(text, limit + 1);
    if (size > limit) {
        return 0;
    }
    for (size_t i = 0; i < size; ++i) {
        const char c = text[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '-' || c == '_' || c == '.')) {
            return 0;
        }
    }
    return 1;
}

static int parse_reply(char* line) {
    const char prefix[] = FACEID_MAGIC " " FACEID_VERB_OK " ";
    if (strncmp(line, prefix, sizeof(prefix) - 1) != 0) {
        return PAM_AUTHINFO_UNAVAIL;
    }
    char* field = line + sizeof(prefix) - 1;
    const char* result = NULL;
    int have_elapsed = 0;
    int have_score = 0;
    for (;;) {
        char* next = strchr(field, ' ');
        if (next != NULL) {
            *next = '\0';
        }
        char* equals = strchr(field, '=');
        if (equals == NULL || equals == field || equals[1] == '\0' ||
            strchr(equals + 1, '=') != NULL) {
            return PAM_AUTHINFO_UNAVAIL;
        }
        *equals = '\0';
        const char* value = equals + 1;
        if (strcmp(field, "result") == 0 && result == NULL) {
            result = value;
        } else if (strcmp(field, "elapsed_ms") == 0 && !have_elapsed &&
                   value[strspn(value, "0123456789")] == '\0') {
            have_elapsed = 1;
        } else if (strcmp(field, "score") == 0 && !have_score &&
                   value[strspn(value, "-.0123456789")] == '\0') {
            have_score = 1;
        } else {
            return PAM_AUTHINFO_UNAVAIL;
        }
        if (next == NULL) {
            break;
        }
        field = next + 1;
    }
    if (result == NULL || !have_elapsed) {
        return PAM_AUTHINFO_UNAVAIL;
    }
    if (strcmp(result, FACEID_RESULT_MATCH) == 0) {
        return PAM_SUCCESS;
    }
    if (strcmp(result, FACEID_RESULT_NOT_ENROLLED) == 0) {
        return PAM_IGNORE;
    }
    if (strcmp(result, FACEID_RESULT_NO_MATCH) == 0 || strcmp(result, FACEID_RESULT_NO_FACE) == 0 ||
        strcmp(result, FACEID_RESULT_SPOOF_SUSPECTED) == 0 ||
        strcmp(result, FACEID_RESULT_TIMEOUT) == 0) {
        return PAM_AUTH_ERR;
    }
    return PAM_AUTHINFO_UNAVAIL;
}

static int transact(int fd, const char* path, const char* request, size_t length,
                    int64_t deadline) {
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    const size_t path_size = strnlen(path, sizeof(address.sun_path));
    if (path_size == 0 || path_size >= sizeof(address.sun_path)) {
        return PAM_AUTHINFO_UNAVAIL;
    }
    memcpy(address.sun_path, path, path_size + 1);
    if (connect(fd, (const struct sockaddr*)&address, sizeof(address)) != 0) {
        if (errno != EINPROGRESS || !wait_socket(fd, POLLOUT, deadline)) {
            return PAM_AUTHINFO_UNAVAIL;
        }
        int error = 0;
        socklen_t size = sizeof(error);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &size) != 0 || error != 0) {
            return PAM_AUTHINFO_UNAVAIL;
        }
    }
    struct ucred peer;
    socklen_t size = sizeof(peer);
    if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size) != 0 || size != sizeof(peer) ||
        peer.uid != 0) {
        return PAM_AUTHINFO_UNAVAIL;
    }

    size_t sent = 0;
    while (sent < length) {
        if (!wait_socket(fd, POLLOUT, deadline)) {
            return PAM_AUTHINFO_UNAVAIL;
        }
        const ssize_t count = send(fd, request + sent, length - sent, MSG_NOSIGNAL);
        if (count < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) {
            continue;
        }
        if (count <= 0) {
            return PAM_AUTHINFO_UNAVAIL;
        }
        sent += (size_t)count;
    }

    char reply[FACEID_MAX_LINE];
    size_t used = 0;
    while (used < sizeof(reply)) {
        if (!wait_socket(fd, POLLIN, deadline)) {
            return PAM_AUTHINFO_UNAVAIL;
        }
        const ssize_t count = recv(fd, reply + used, sizeof(reply) - used, 0);
        if (count < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) {
            continue;
        }
        if (count <= 0) {
            return PAM_AUTHINFO_UNAVAIL;
        }
        const size_t end = used + (size_t)count;
        for (; used < end; ++used) {
            if (reply[used] == '\n') {
                reply[used] = '\0';
                return parse_reply(reply);
            }
            if (reply[used] < ' ' || reply[used] > '~') {
                return PAM_AUTHINFO_UNAVAIL;
            }
        }
    }
    return PAM_AUTHINFO_UNAVAIL;
}

int pam_sm_authenticate(pam_handle_t* pamh, int flags, int argc, const char** argv) {
    const void* rhost = NULL;
    const void* tty = NULL;
    const void* item = NULL;
    if (pam_get_item(pamh, PAM_RHOST, &rhost) != PAM_SUCCESS ||
        pam_get_item(pamh, PAM_TTY, &tty) != PAM_SUCCESS ||
        pam_get_item(pamh, PAM_SERVICE, &item) != PAM_SUCCESS) {
        return PAM_AUTHINFO_UNAVAIL;
    }
    const char* service = item;
    if ((rhost != NULL && ((const char*)rhost)[0] != '\0') ||
        (tty != NULL && strcmp(tty, "ssh") == 0) ||
        (service != NULL && strcmp(service, "sshd") == 0) ||
        pam_getenv(pamh, "SSH_CONNECTION") != NULL || getenv("SSH_CONNECTION") != NULL) {
        return PAM_IGNORE;
    }
    const char* user = NULL;
    if (pam_get_user(pamh, &user, NULL) != PAM_SUCCESS || !valid_token(user, 32) ||
        !valid_token(service, 64)) {
        return PAM_AUTHINFO_UNAVAIL;
    }

    long timeout = DEFAULT_TIMEOUT_MS;
    const char* path = FACEID_SOCKET_PATH;
    for (int i = 0; i < argc; ++i) {
        if (strncmp(argv[i], "timeout=", 8) == 0) {
            const char* number = argv[i] + 8;
            char* end = NULL;
            errno = 0;
            timeout = strtol(number, &end, 10);
            if (errno != 0 || end == number || *end != '\0' || timeout < MIN_TIMEOUT_MS ||
                timeout > MAX_TIMEOUT_MS) {
                return PAM_AUTHINFO_UNAVAIL;
            }
        } else if (strncmp(argv[i], "socket=/", 8) == 0) {
            path = argv[i] + 7;
        } else {
            return PAM_AUTHINFO_UNAVAIL;
        }
    }
    char request[FACEID_MAX_LINE];
    const int length = snprintf(request, sizeof(request),
                                FACEID_MAGIC " " FACEID_VERB_AUTH
                                             " user=%s service=%s timeout_ms=%ld require_ir=1\n",
                                user, service, timeout);
    if (length < 0 || (size_t)length >= sizeof(request)) {
        return PAM_AUTHINFO_UNAVAIL;
    }
    if (((unsigned int)flags & PAM_SILENT) == 0 &&
        pam_info(pamh, "%s", "Looking for your face…") != PAM_SUCCESS) {
        return PAM_AUTHINFO_UNAVAIL;
    }
    const int64_t now = monotonic_ms();
    if (now < 0) {
        return PAM_AUTHINFO_UNAVAIL;
    }
    const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) {
        return PAM_AUTHINFO_UNAVAIL;
    }
    const int result = transact(fd, path, request, (size_t)length, now + timeout);
    return close(fd) == 0 ? result : PAM_AUTHINFO_UNAVAIL;
}

int pam_sm_setcred(pam_handle_t* pamh, int flags, int argc, const char** argv) {
    (void)pamh;
    (void)flags;
    (void)argc;
    (void)argv;
    return PAM_IGNORE;
}

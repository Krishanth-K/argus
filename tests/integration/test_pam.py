"""Exercise the built module through Linux-PAM using a private configuration."""

from __future__ import annotations

import argparse
import ctypes as c
import os
import pwd
import socket
from pathlib import Path
from tempfile import TemporaryDirectory
from threading import Thread

PAM_SUCCESS = 0
PAM_RHOST = 4
PAM_SILENT = 0x8000
PAM_CONV_ERR = 19
CONVERSE = c.CFUNCTYPE(c.c_int, c.c_int, c.c_void_p, c.c_void_p, c.c_void_p)


class PamConversation(c.Structure):
    _fields_ = [("callback", CONVERSE), ("data", c.c_void_p)]


def authenticate(directory, remote=False, service="faceid-fixture"):
    pam = c.CDLL("libpam.so.0")
    pam.pam_start_confdir.argtypes = [
        c.c_char_p,
        c.c_char_p,
        c.POINTER(PamConversation),
        c.c_char_p,
        c.POINTER(c.c_void_p),
    ]
    pam.pam_authenticate.argtypes = [c.c_void_p, c.c_int]
    pam.pam_set_item.argtypes = [c.c_void_p, c.c_int, c.c_void_p]
    pam.pam_end.argtypes = [c.c_void_p, c.c_int]
    handle = c.c_void_p()
    conversation = PamConversation(CONVERSE(lambda *_: PAM_CONV_ERR), None)
    user = os.fsencode(pwd.getpwuid(os.getuid()).pw_name)
    result = pam.pam_start_confdir(
        service.encode("ascii"),
        user,
        c.byref(conversation),
        os.fsencode(directory),
        c.byref(handle),
    )
    assert result == PAM_SUCCESS, result
    try:
        if remote:
            assert (
                pam.pam_set_item(handle, PAM_RHOST, c.c_char_p(b"remote.example"))
                == PAM_SUCCESS
            )
        result = pam.pam_authenticate(handle, PAM_SILENT)
        return result
    finally:
        assert pam.pam_end(handle, result) == PAM_SUCCESS


def run_case(
    directory, module, response, expected, *, fallback=False, remote=False, kde=False
):
    path = directory / "faceid.sock"
    path.unlink(missing_ok=True)
    if kde:
        service = "kde-face"
        template = Path(__file__).resolve().parents[2] / "dist/pam.d/kde-face"
        stack = template.read_text(encoding="ascii").replace(
            "pam_faceid.so socket=/run/faceid/kde.sock", f"{module} socket={path}"
        )
    else:
        service = "faceid-fixture"
        stack = (
            f"auth sufficient {module} timeout=400 socket={path}\n"
            f"auth required {'pam_permit.so' if fallback else 'pam_deny.so'}\n"
        )
    (directory / service).write_text(stack, encoding="ascii")
    if response is None:
        assert (authenticate(directory, remote, service) == PAM_SUCCESS) == expected
        return

    with socket.socket(socket.AF_UNIX) as server:
        server.bind(str(path))
        server.listen()
        server.settimeout(1.0)
        request = []

        def respond():
            try:
                client, _ = server.accept()
            except TimeoutError:
                return
            with client, client.makefile("rb") as stream:
                client.settimeout(0.8)
                line = stream.readline(1025)
                request.append(line)
                if line:
                    try:
                        client.sendall(response[:15])
                        client.sendall(response[15:])
                    except BrokenPipeError:
                        pass

        worker = Thread(target=respond)
        worker.start()
        try:
            result = authenticate(directory, remote, service)
            assert (result == PAM_SUCCESS) == expected, (response, result)
        finally:
            worker.join()
        if remote:
            assert not request, request
        elif os.getuid() == 0:
            assert len(request) == 1 and request[0].startswith(b"FACEID/1 AUTH "), (
                request
            )
            assert f" service={service} ".encode() in request[0], request
            assert request[0].endswith(b"require_ir=1\n"), request


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("module", type=Path)
    module = parser.parse_args().module.resolve(strict=True)
    match = b"FACEID/1 OK elapsed_ms=3 result=match\n"
    with TemporaryDirectory(prefix="faceid-pam-") as path:
        directory = Path(path)
        run_case(directory, module, match, os.getuid() == 0)
        run_case(
            directory,
            module,
            b"FACEID/1 OK result=spoof_suspected elapsed_ms=3\n",
            False,
        )
        run_case(
            directory,
            module,
            b"FACEID/1 OK result=match result=no_match elapsed_ms=3\n",
            False,
        )
        run_case(directory, module, b"FACEID/1 OK result=match\n", False)
        run_case(
            directory,
            module,
            b"FACEID/1 OK result=not_enrolled elapsed_ms=3\n",
            True,
            fallback=True,
        )
        run_case(directory, module, None, True, fallback=True)
        run_case(directory, module, match, True, fallback=True, remote=True)
        run_case(directory, module, None, False, kde=True)
        run_case(directory, module, match, os.getuid() == 0, kde=True)
        run_case(
            directory,
            module,
            b"FACEID/1 OK result=timeout elapsed_ms=20\n",
            False,
            kde=True,
        )
    print("PAM response, fallback and remote-session checks passed")


if __name__ == "__main__":
    main()

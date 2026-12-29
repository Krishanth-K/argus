"""Check dual socket activation in a private tmpfs mounted over /run/faceid."""

import argparse
import os
import pwd
import socket
import subprocess
import time
from pathlib import Path
from tempfile import TemporaryDirectory


def exchange(path, request):
    with socket.socket(socket.AF_UNIX) as client:
        client.settimeout(5)
        client.connect(str(path))
        client.sendall(f"FACEID/1 {request}\n".encode())
        with client.makefile("rb") as stream:
            return stream.readline().decode().strip()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("daemon", type=Path)
    parser.add_argument("models", type=Path)
    args = parser.parse_args()
    daemon = args.daemon.resolve(strict=True)
    models = args.models.resolve(strict=True)
    run = Path("/run/faceid")
    if os.getuid() == 0 or run.stat().st_uid != os.getuid() or not run.is_mount():
        raise SystemExit("requires an unprivileged private mount at /run/faceid")
    admin, kde = run / "faceid.sock", run / "kde.sock"
    user = pwd.getpwuid(os.getuid()).pw_name
    with TemporaryDirectory(prefix="faceid-kde-") as temp:
        folder = Path(temp)
        config = folder / "config.toml"
        key = folder / "key"
        subprocess.run([daemon, "--init-key", key], check=True)
        config.write_text(
            f'[paths]\nmodels="{models}"\ntemplates="{folder}"\nkey="{key}"\n'
            '[camera]\nir_device="/dev/faceid-no-camera"\n'
            "[services]\nkde-face=true\nfaceid-test=true\n"
            "[auth]\nenabled=true\n[thresholds]\n"
            "min_emitter_delta=1.0\nmin_emitter_deviation=1.0\n",
            encoding="utf-8",
        )
        for paths in ((kde, admin), (admin, kde), (admin,)):
            command = [
                "systemd-socket-activate",
                *(f"--listen={p}" for p in paths),
                str(daemon),
                "--config",
                str(config),
            ]
            with subprocess.Popen(command) as server:
                try:
                    deadline = time.monotonic() + 5
                    while not all(p.exists() for p in paths):
                        assert server.poll() is None and time.monotonic() < deadline
                        time.sleep(0.02)
                    assert (
                        exchange(admin, "STATUS")
                        == "FACEID/1 OK authentication=enabled"
                    )
                    request = f"AUTH user={user} service=kde-face timeout_ms=1000 require_ir=1"
                    assert exchange(admin, request).startswith("FACEID/1 ERR ")
                    if kde in paths:
                        for message in (
                            "STATUS",
                            f"LIST user={user}",
                            f"ENROLL user={user} label=example",
                            f"REMOVE user={user}",
                            request.replace("kde-face", "faceid-diagnostic"),
                            request.replace("kde-face", "faceid-test"),
                            request.replace(f"user={user}", "user=root"),
                            request.replace("require_ir=1", "require_ir=0"),
                            request,  # This process is not Plasma's worker.
                        ):
                            assert (
                                exchange(kde, message)
                                == "FACEID/1 ERR code=auth_unavailable"
                            ), message
                    assert exchange(admin, f"LIST user={user}") == "FACEID/1 OK"
                finally:
                    server.terminate()
                    server.wait(timeout=5)
                    for path in paths:
                        path.unlink(missing_ok=True)
    print("KDE socket isolation and activation checks passed")


if __name__ == "__main__":
    main()

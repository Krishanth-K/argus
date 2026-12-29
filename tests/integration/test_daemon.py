"""Check the built CLI and daemon over a temporary Unix socket without PAM."""

import argparse
import os
import pwd
import socket
import subprocess
import time
from pathlib import Path
from tempfile import TemporaryDirectory


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("daemon", type=Path)
    parser.add_argument("cli", type=Path)
    parser.add_argument("models", type=Path)
    parser.add_argument(
        "--desktop-scope",
        action="store_true",
        help="run from a systemd user unit on an active local desktop with lid open",
    )
    args = parser.parse_args()
    daemon, cli, models = (
        path.resolve(strict=True) for path in (args.daemon, args.cli, args.models)
    )
    account = pwd.getpwuid(os.getuid()).pw_name

    with TemporaryDirectory(prefix="faceid-daemon-") as temp:
        directory = Path(temp)
        key = directory / "key"
        templates = directory / "templates"
        templates.mkdir(mode=0o700)
        path = directory / "faceid.sock"
        config = directory / "config.toml"
        config.write_text(
            f'[paths]\nmodels = "{models}"\ntemplates = "{templates}"\nkey = "{key}"\n'
            '[camera]\nir_device = "/dev/faceid-no-camera"\n[auth]\nenabled = false\n'
            "[services]\nfaceid-test = true\n",
            encoding="utf-8",
        )
        invalid = subprocess.run(
            [cli, "config", "--file", config, "set", "auth.enabled", "true"],
            text=True,
            capture_output=True,
            timeout=8,
            check=False,
        )
        assert invalid.returncode == 1 and "liveness thresholds" in invalid.stderr, (
            invalid
        )
        disabled = subprocess.check_output(
            [cli, "config", "--file", config, "get", "auth.enabled"],
            text=True,
            timeout=8,
        )
        assert disabled.strip() == "false", disabled

        def set_config(key, value, expected=0):
            result = subprocess.run(
                [cli, "config", "--file", config, "set", key, value],
                text=True,
                capture_output=True,
                timeout=8,
                check=False,
            )
            assert result.returncode == expected, result
            return result

        set_config("thresholds.min_emitter_delta", "1.0")
        rejected = set_config("auth.enabled", "true", expected=1)
        assert "liveness thresholds" in rejected.stderr, rejected
        set_config("thresholds.min_emitter_deviation", "-1.0", expected=1)
        set_config("thresholds.min_emitter_deviation", "1.0")
        set_config("auth.enabled", "true")
        set_config("thresholds.min_emitter_delta", "0.0", expected=1)
        if args.desktop_scope:
            set_config("services.sudo", "true")
            set_config("services.sddm", "true")
        else:
            set_config("auth.enabled", "false")
        subprocess.run(
            [cli, "config", "--file", config, "set", "thresholds.ir", "0.72"],
            check=True,
            timeout=8,
        )
        subprocess.run([daemon, "--init-key", key], check=True)
        with subprocess.Popen([daemon, "--config", config, "--socket", path]) as server:
            try:
                deadline = time.monotonic() + 5
                while not path.exists():
                    assert server.poll() is None, server.returncode
                    assert time.monotonic() < deadline, "daemon socket did not appear"
                    time.sleep(0.02)

                def run(command, expected, text):
                    result = subprocess.run(
                        [cli, "--socket", path, *command],
                        text=True,
                        capture_output=True,
                        timeout=8,
                        check=False,
                    )
                    assert result.returncode == expected, result
                    assert text in result.stdout + result.stderr, result

                state = "enabled" if args.desktop_scope else "disabled"
                run(["doctor"], 0, f"PAM authentication: {state}")
                run(["list", "--user", account], 0, "No enrolled labels")
                run(["test", "--user", account], 1, "not_enrolled")
                run(["enroll", "--user", account], 1, "camera_unavailable")

                def authenticate(service, user=account):
                    with socket.socket(socket.AF_UNIX) as client:
                        client.settimeout(2)
                        client.connect(str(path))
                        client.sendall(
                            f"FACEID/1 AUTH user={user} service={service} "
                            "timeout_ms=1000 require_ir=1\n".encode()
                        )
                        with client.makefile("rb") as connection:
                            return connection.readline()

                denied = b"FACEID/1 ERR code=auth_unavailable\n"
                reply = authenticate("faceid-test")
                if args.desktop_scope:
                    # An empty store proves we passed the session gate without using a camera.
                    assert b"result=not_enrolled" in reply, reply
                    assert authenticate("faceid-test", "root") == denied
                    assert authenticate("sudo") == denied
                    assert authenticate("sddm") == denied
                else:
                    assert reply == denied, reply
            finally:
                server.terminate()
                server.wait(timeout=5)
    print("Daemon and CLI integration checks passed")


if __name__ == "__main__":
    main()

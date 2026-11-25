#!/usr/bin/env python3
"""Noninteractive tests: private runtime directory, headless/pixman only."""
import os
from pathlib import Path
import signal
import stat
import socket
import subprocess
import sys
import tempfile
import time

binary = Path(sys.argv[1]).resolve()
client = Path(sys.argv[2]).resolve() if len(sys.argv) > 2 else None
config = Path(__file__).resolve().parent.parent / "config/default.toml"


def run(env, *args, expected=0):
    command = [str(binary), *args]
    try:
        result = subprocess.run(command, env=env, stdout=subprocess.PIPE,
                                stderr=subprocess.PIPE, timeout=10)
    except subprocess.TimeoutExpired as error:
        output = (error.stderr or b"").decode(errors="replace")
        raise AssertionError(f"startup/CLI timeout after 10s: {command}\n{output}") from error
    if result.returncode != expected:
        raise AssertionError(f"{args}: exit {result.returncode}\n{result.stderr.decode()}")
    return result


with tempfile.TemporaryDirectory(prefix="rustwood-smoke-") as tmp:
    runtime = Path(tmp)
    env = os.environ.copy()
    env.update(XDG_RUNTIME_DIR=tmp, XDG_CONFIG_HOME=tmp,
               WLR_BACKENDS="headless", WLR_HEADLESS_OUTPUTS="1", WLR_RENDERER="pixman")
    for key in ("WAYLAND_DISPLAY", "WAYLAND_SOCKET", "DISPLAY"):
        env.pop(key, None)
    run(env, "--help")
    run(env, "--version")
    run(env, "--check-config")  # absent default is allowed
    run(env, "--config", str(config), "--check-config")
    run(env, "--config", tmp + "/missing.toml", "--check-config", expected=1)
    bad = runtime / "bad.toml"
    bad.write_text("[general\nterminal = 3")
    run(env, "--config", str(bad), "--check-config", expected=1)
    run(dict(env, WLR_BACKENDS="rustwood-invalid"), expected=1)
    invalid_runtime = dict(env, XDG_RUNTIME_DIR=tmp + "/missing-runtime")
    run(invalid_runtime, expected=1)
    probe = socket.socket(socket.AF_UNIX)
    try:
        probe.bind(str(runtime / "bind-probe"))
    except PermissionError:
        # Still exercise production socket-failure cleanup; do not pretend that
        # unavailable real socket/client operations passed.
        failure=run(env, expected=1)
        assert b"cannot create Wayland socket" in failure.stderr
        print("SKIP: sandbox denies Unix bind(); CLI/config/backend/socket failure cleanup passed")
        sys.exit(77)
    finally:
        probe.close()
    (runtime / "bind-probe").unlink()
    for sig in (signal.SIGTERM, signal.SIGINT):
        for iteration in range(3):
            logpath = runtime / f"{sig.name}-{iteration}.log"
            with logpath.open("w+b") as log:
                proc = subprocess.Popen([str(binary), "--config", str(config)],
                                        env=env, stdout=log, stderr=log)
                try:
                    deadline = time.monotonic() + 10
                    while not any(stat.S_ISSOCK(p.stat().st_mode) for p in runtime.glob(f"rustwood-{proc.pid}-*")):
                        if proc.poll() is not None:
                            raise AssertionError(f"startup failed: {logpath.read_text()}")
                        if time.monotonic() >= deadline:
                            raise AssertionError("startup timed out")
                        time.sleep(0.02)  # test-only bounded readiness wait
                    # Socket is created before backend_start: roundtrips below
                    # wait until the compositor is actually serving requests.
                    if client:
                        socket = next(p for p in runtime.glob(f"rustwood-{proc.pid}-*")
                                      if not p.name.endswith(".lock"))
                        try:
                            result = subprocess.run([str(client), "--no-input"],
                                                    env=dict(env, WAYLAND_DISPLAY=socket.name),
                                                    capture_output=True, timeout=15)
                        except subprocess.TimeoutExpired as error:
                            stderr = (error.stderr or b"").decode(errors="replace")
                            raise AssertionError(f"client timeout: {client}\n{stderr}\ncompositor log: {logpath}\n{logpath.read_text()}") from error
                        if result.returncode:
                            raise AssertionError(f"client exit {result.returncode}\n{result.stderr.decode()}\ncompositor log: {logpath}\n{logpath.read_text()}")
                    if proc.poll() is not None:
                        raise AssertionError(f"compositor exited on client disconnect: {proc.returncode}\n{logpath.read_text()}")
                    proc.send_signal(sig)
                    status = proc.wait(timeout=10)
                    if status != 0:
                        raise AssertionError(f"shutdown exit {status}: {logpath.read_text()}")
                    if list(runtime.glob(f"rustwood-{proc.pid}-*")):
                        raise AssertionError("socket or lock leaked after shutdown")
                finally:
                    if proc.poll() is None:
                        proc.kill()
                        proc.wait(timeout=5)
    print("CLI, configuration failures, backend/socket failures, 6 start/stop cycles: OK")

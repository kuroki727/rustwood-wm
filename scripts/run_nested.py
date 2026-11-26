#!/usr/bin/env python3
"""Foreground nested launcher. Signals target only its own compositor child."""
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parent.parent
binary = Path(os.environ.get("RUSTWOOD_BINARY", root / "build-debug/rustwood-wm")).resolve()
env = os.environ.copy()
if not env.get("WAYLAND_DISPLAY") or not env.get("XDG_RUNTIME_DIR"):
    sys.exit("run-nested: an existing Wayland session is required")
if not binary.is_file():
    sys.exit(f"run-nested: build the compositor first: {binary}")
# The backend uses the parent display. Only spawned applications get the new one.
env["WLR_BACKENDS"] = "wayland"
outputs = env.get("RUSTWOOD_NESTED_OUTPUTS", "1")
if not outputs.isdecimal() or not 1 <= int(outputs) <= 8:
    sys.exit("run-nested: RUSTWOOD_NESTED_OUTPUTS must be an integer from 1 to 8")
env["WLR_WL_OUTPUTS"] = outputs
env.pop("WAYLAND_SOCKET", None)
logroot = root / "local" / "nested"
logroot.mkdir(parents=True, exist_ok=True)
session = Path(tempfile.mkdtemp(prefix="session-", dir=logroot))
args = [str(binary), "--config", str(root / "config/default.toml"), *sys.argv[1:]]
process = None
requested_signal = None


def stop(signum, _frame):
    global requested_signal
    requested_signal = signum
    if process is not None and process.poll() is None:
        try:
            process.send_signal(signum)
        except ProcessLookupError:
            pass


signal.signal(signal.SIGINT, stop)
signal.signal(signal.SIGTERM, stop)
with (session / "compositor.log").open("wb") as log:
    process = subprocess.Popen(args, env=env, stdout=log, stderr=subprocess.STDOUT,
                               start_new_session=True)
    try:
        if requested_signal is not None:
            stop(requested_signal, None)
        (session / "pid").write_text(f"{process.pid}\n")
        print(f"Rustwood PID: {process.pid}\nLog: {session / 'compositor.log'}", flush=True)
        print("Stop with Ctrl+C here, Super+Shift+Q inside Rustwood, or:", flush=True)
        print(f"  kill -TERM {process.pid}", flush=True)
        status = process.wait()
    finally:
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
(session / "exit-status").write_text(f"{status}\n")
sys.exit(status if status >= 0 else 128 - status)

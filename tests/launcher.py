#!/usr/bin/env python3
"""Launcher checks using an owned mock child; never opens a GUI."""
import json
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import time

root = Path(__file__).resolve().parent.parent
with tempfile.TemporaryDirectory(prefix="rustwood-launcher-") as tmp:
    mock = Path(tmp) / "mock.py"
    mock.write_text('''#!/usr/bin/env python3
import json, os, signal, sys
signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
signal.signal(signal.SIGINT, lambda *_: sys.exit(0))
print(json.dumps({k: os.getenv(k) for k in ("WLR_BACKENDS", "WLR_WL_OUTPUTS", "WAYLAND_DISPLAY", "WAYLAND_SOCKET")}), flush=True)
signal.pause()
''')
    mock.chmod(0o700)
    env = dict(os.environ, RUSTWOOD_BINARY=str(mock), WAYLAND_DISPLAY="parent-mock",
               XDG_RUNTIME_DIR=tmp, WAYLAND_SOCKET="42", WLR_BACKENDS="drm")
    for signum in (signal.SIGINT, signal.SIGTERM):
        process = subprocess.Popen([str(root / "scripts/run-nested.sh"), "--debug"], env=env,
                                   stdout=subprocess.PIPE, text=True)
        try:
            pidline = process.stdout.readline()
            logline = process.stdout.readline()
            assert pidline.startswith("Rustwood PID: "), pidline
            log = Path(logline.removeprefix("Log: ").strip())
            deadline = time.monotonic() + 5
            while not log.exists() or not log.read_text().strip():
                assert time.monotonic() < deadline, "mock startup timeout"
                time.sleep(0.02)
            assert json.loads(log.read_text()) == {
                "WLR_BACKENDS": "wayland", "WLR_WL_OUTPUTS": "1",
                "WAYLAND_DISPLAY": "parent-mock", "WAYLAND_SOCKET": None}
            process.send_signal(signum)
            assert process.wait(timeout=5) == 0
            assert (log.parent / "exit-status").read_text().strip() == "0"
            assert int((log.parent / "pid").read_text()) == int(pidline.split(":")[1])
        finally:
            if process.poll() is None:
                process.terminate()
                process.wait(timeout=5)
    # A real executable --help path exits before backend creation: no GUI.
    env["RUSTWOOD_BINARY"] = str(Path(sys.argv[1]).resolve())
    result = subprocess.run([str(root / "scripts/run-nested.sh"), "--help"], env=env,
                            capture_output=True, text=True, timeout=5)
    if result.returncode:
        logline=next(line for line in result.stdout.splitlines() if line.startswith("Log: "))
        raise AssertionError(Path(logline.removeprefix("Log: ")).read_text())
    print("launcher backend/environment/PID/logs/SIGINT/SIGTERM and real CLI: OK")

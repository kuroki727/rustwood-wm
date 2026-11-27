#!/usr/bin/env python3
"""Staged install and launcher checks: never execute a real compositor backend."""
import importlib.machinery
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from unittest.mock import patch

ROOT = Path(__file__).resolve().parent.parent
BINARY = str(Path(sys.argv[1]).resolve())
checks = 0


def run(action, dest, *args, ok=True):
    global checks
    result = subprocess.run([str(ROOT / f"scripts/{action}-session.sh"), "--destdir", str(dest),
                             "--binary", BINARY, *args], capture_output=True, text=True)
    assert (result.returncode == 0) == ok, result.stdout + result.stderr
    checks += 1
    return result


with tempfile.TemporaryDirectory(prefix="rustwood-session-test-") as temp:
    tmp = Path(temp)
    stage = tmp / "stage"
    run("install", stage)
    binary = stage / "usr/local/libexec/rustwood-wm"
    launcher = stage / "usr/local/bin/rustwood-session"
    desktop = stage / "usr/share/wayland-sessions/rustwood-wm.desktop"
    subprocess.run(["desktop-file-validate", str(desktop)], check=True)
    assert binary.read_bytes() == Path(BINARY).read_bytes()
    assert binary.stat().st_mode & 0o777 == 0o755
    assert launcher.stat().st_mode & 0o777 == 0o755
    assert "Name=Rustwood WM\n" in desktop.read_text()
    assert "Exec=/usr/local/bin/rustwood-session\n" in desktop.read_text()
    assert "TryExec=/usr/local/bin/rustwood-session\n" in desktop.read_text()
    run("install", stage)  # idempotent, including upgrade from owned files
    sentinel = stage / "usr/share/wayland-sessions/niri.desktop"
    sentinel.write_text("leave this alone")
    original = launcher.read_bytes()
    launcher.write_bytes(b"modified")
    run("uninstall", stage, ok=False)
    run("install", stage, ok=False)
    assert binary.exists()  # preflight refused before any removal
    launcher.write_bytes(original)
    run("uninstall", stage)
    run("uninstall", stage)
    assert sentinel.read_text() == "leave this alone"
    assert not binary.exists() and not launcher.exists() and not desktop.exists()
    launcher.parent.mkdir(parents=True, exist_ok=True)
    launcher.write_text("foreign")
    run("install", stage, ok=False)
    assert launcher.read_text() == "foreign"
    launcher.unlink()
    launcher.symlink_to(sentinel)
    run("install", stage, ok=False)
    launcher.unlink()
    run("install", stage, "--binary", str(tmp / "missing"), ok=False)
    # Unit-level exec interception tests the exact production launcher source.
    loader = importlib.machinery.SourceFileLoader("rustwood_session", str(ROOT / "scripts/rustwood-session"))
    spec = importlib.util.spec_from_loader(loader.name, loader)
    module = importlib.util.module_from_spec(spec)
    loader.exec_module(module)
    runtime = tmp / "runtime"
    runtime.mkdir(mode=0o700)
    module.BINARY = BINARY
    env = dict(HOME=str(tmp), PATH=os.environ["PATH"], XDG_RUNTIME_DIR=str(runtime),
               XDG_STATE_HOME=str(tmp / "state"), DBUS_SESSION_BUS_ADDRESS="parent-bus",
               NIRI_SOCKET="parent-niri", WLR_RENDERER="bad", WLR_DRM_DEVICES="bad")
    class Executed(Exception):
        pass
    captured = {}
    def execute(path, args, child_env):
        captured.update(path=path, args=args, env=child_env)
        raise Executed()
    with patch.dict(os.environ, env, clear=True), patch.object(os, "geteuid", return_value=1000), \
            patch.object(os, "execve", side_effect=execute), patch.object(os, "dup2"):
        try:
            with patch.object(sys, "argv", ["rustwood-session", "--debug"]):
                module.main()
        except Executed:
            pass
        assert captured["args"][-2:] == [BINARY, "--debug"]
        child = captured["env"]
        assert child["WLR_BACKENDS"] == "drm,libinput"
        assert child["XDG_CURRENT_DESKTOP"] == "Rustwood"
        assert child["RUSTWOOD_SESSION_PRIVATE_BUS"] == "1"
        assert not any(k in child for k in ("DBUS_SESSION_BUS_ADDRESS", "NIRI_SOCKET", "WLR_RENDERER", "WLR_DRM_DEVICES"))
        for key in ("WAYLAND_DISPLAY", "DISPLAY", "WAYLAND_SOCKET"):
            with patch.dict(os.environ, {key: "parent"}):
                try:
                    module.main()
                    raise AssertionError("inherited desktop accepted")
                except RuntimeError as error:
                    assert "graphical display" in str(error)
        runtime.chmod(0o755)
        try:
            module.main()
            raise AssertionError("invalid runtime accepted")
        except RuntimeError as error:
            assert "0700" in str(error)
        runtime.chmod(0o700)
        module.BINARY = str(tmp / "missing")
        try:
            module.main()
            raise AssertionError("missing binary accepted")
        except RuntimeError as error:
            assert "missing executable" in str(error)
    # Real exec/D-Bus wrapper with a fake child verifies private bus and exit status.
    # No environment variable can override the production binary path.
    fake = tmp / "fake-compositor"
    fake.write_text('#!/usr/bin/python3\nimport os,sys\nassert os.environ["WLR_BACKENDS"] == "drm,libinput"\nassert os.environ["DBUS_SESSION_BUS_ADDRESS"] != "parent-bus"\nprint("mock compositor failure", flush=True)\nsys.exit(23)\n')
    fake.chmod(0o755)
    test_launcher = tmp / "launcher"
    test_launcher.write_text((ROOT / "scripts/rustwood-session").read_text().replace(
        'BINARY = "/usr/local/libexec/rustwood-wm"', f'BINARY = {str(fake)!r}'))
    # Separate a sandbox capability failure from a launcher failure.
    import socket
    probe=socket.socket(socket.AF_UNIX)
    try:
        probe.bind(str(tmp / "bus-capability-probe"))
    except PermissionError:
        print(f"PASS: launcher guards/environment and {checks} staged operations; SKIP private D-Bus: Unix bind denied")
        sys.exit(77)
    finally:
        probe.close()
    if os.geteuid() != 0:
        proc = subprocess.run([sys.executable, str(test_launcher)], env=env, capture_output=True)
        assert proc.returncode == 23, proc.stderr.decode()
        assert any("mock compositor failure" in p.read_text() for p in (tmp / "state").glob("rustwood-wm/session-*/session.log"))
print(f"session launcher guards/environment, private D-Bus/exit/log, {checks} staged operations: OK")

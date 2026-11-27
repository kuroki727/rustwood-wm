#!/usr/bin/env python3
"""Install only a fixed set of owned files. --destdir permits unprivileged staging."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent.parent
FILES = ("usr/local/libexec/rustwood-wm", "usr/local/bin/rustwood-session",
         "usr/share/wayland-sessions/rustwood-wm.desktop", "usr/local/bin/rustwoodctl")
MANIFEST = "usr/local/share/rustwood-wm/session-files.json"


def digest(data):
    return hashlib.sha256(data).hexdigest()


def target(root, name):
    path = root / name
    # Reject symlinks in every component, including the staging root itself.
    for component in (path, *path.parents):
        if component.is_symlink():
            raise RuntimeError(f"refusing symlink: {component}")
    return path


def atomic(path, data, mode):
    path.parent.mkdir(parents=True, exist_ok=True)
    fd, temporary = tempfile.mkstemp(prefix=".rustwood-", dir=path.parent)
    try:
        with os.fdopen(fd, "wb") as stream:
            stream.write(data)
            stream.flush()
            os.fchmod(stream.fileno(), mode)
            os.fsync(stream.fileno())
        os.replace(temporary, path)
    finally:
        if os.path.exists(temporary):
            os.unlink(temporary)


def run(args):
    root = Path(os.path.abspath(args.destdir))
    if root == Path("/") and os.geteuid() != 0:
        raise RuntimeError("system installation/removal requires sudo; use --destdir for staging")
    paths = {name: target(root, name) for name in (*FILES, MANIFEST)}
    manifest = paths[MANIFEST]
    owned = {}
    if manifest.exists():
        owned = json.loads(manifest.read_text())
        if not isinstance(owned, dict) or set(owned) not in (set(FILES), set(FILES[:-1])):
            raise RuntimeError("invalid Rustwood session manifest")
    for name in FILES:
        path = paths[name]
        if path.exists() and (name not in owned or digest(path.read_bytes()) != owned[name]):
            raise RuntimeError(f"refusing to overwrite/remove unowned or modified file: {path}")
    if args.action == "uninstall":
        for name in FILES:
            if paths[name].exists():
                paths[name].unlink()
                print(f"removed {paths[name]}")
        manifest.unlink(missing_ok=True)
        # Shared directories, logs and user configuration are deliberately retained.
        return
    binary = Path(args.binary)
    if not binary.is_file() or not os.access(binary, os.X_OK):
        raise RuntimeError(f"release binary is missing or not executable: {binary}")
    if binary.read_bytes()[:4] != b"\x7fELF":
        raise RuntimeError("the installed compositor must be an ELF binary")
    # Verify a release build when using the default build directory.
    if binary.absolute() == (ROOT / "build-release/rustwood-wm").absolute():
        options = json.loads((ROOT / "build-release/meson-info/intro-buildoptions.json").read_text())
        if not any(o['name'] == 'buildtype' and o['value'] == 'release' for o in options):
            raise RuntimeError("build-release must have buildtype=release")
    subprocess.run([str(binary.resolve()), "--check-config", "--config", str(ROOT / "config/default.toml")],
                   check=True)
    desktop = ROOT / "session/rustwood-wm.desktop"
    subprocess.run(["desktop-file-validate", str(desktop)], check=True)
    contents = {FILES[0]: (binary.read_bytes(), 0o755),
                FILES[1]: ((ROOT / "scripts/rustwood-session").read_bytes(), 0o755),
                FILES[2]: (desktop.read_bytes(), 0o644),
                FILES[3]: ((ROOT / "scripts/rustwoodctl").read_bytes(), 0o755)}
    contents[MANIFEST] = (json.dumps({name: digest(data) for name, (data, _) in contents.items()},
                                  indent=2).encode() + b"\n", 0o644)
    backups = {name: (path.read_bytes(), path.stat().st_mode & 0o777) if path.exists() else None
               for name, path in paths.items()}
    changed = []
    try:
        for name, (data, mode) in contents.items():
            atomic(paths[name], data, mode)
            changed.append(name)
            print(f"installed {paths[name]}")
    except BaseException:
        for name in reversed(changed):
            old = backups[name]
            if old is None:
                paths[name].unlink(missing_ok=True)
            else:
                atomic(paths[name], *old)
        raise


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("install", "uninstall"))
    parser.add_argument("--destdir", default="/", help="staging root; installed paths remain absolute")
    parser.add_argument("--binary", default=str(ROOT / "build-release/rustwood-wm"))
    args = parser.parse_args()
    try:
        run(args)
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
        parser.exit(1, f"rustwood session {args.action}: {error}\n")


if __name__ == "__main__":
    main()

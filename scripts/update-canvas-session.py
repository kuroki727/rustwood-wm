#!/usr/bin/env python3
"""Freeze a binary/config update and rollback snapshot; never modify SDDM or Niri."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import pwd
import subprocess
import sys
import tomllib

from session_files import atomic, target

ROOT = Path(__file__).resolve().parent.parent
BINARY = 'usr/local/libexec/rustwood-wm'
MANIFEST = 'usr/local/share/rustwood-wm/session-files.json'


def sha(data):
    return hashlib.sha256(data).hexdigest()


def snapshot(path):
    return {'sha256': sha(path.read_bytes()), 'mode': path.stat().st_mode & 0o777,
            'uid': path.stat().st_uid, 'gid': path.stat().st_gid} if path.exists() else None


def dump_toml(data):
    lines = []
    def table(value, prefix=''):
        if prefix:
            lines.extend(['', '[' + prefix + ']'])
        for key, item in value.items():
            if not isinstance(item, dict):
                encoded = str(item).lower() if isinstance(item, bool) else json.dumps(item, ensure_ascii=False)
                lines.append(json.dumps(key) + ' = ' + encoded)
        for key, item in value.items():
            if isinstance(item, dict):
                table(item, prefix + '.' + key if prefix else key)
    table(data)
    return '\n'.join(lines).lstrip() + '\n'


def prepare(args):
    dest = args.review.absolute()
    if dest.exists():
        raise RuntimeError('review directory exists; select a new directory')
    root = args.root.absolute()
    binary, manifest = target(root, BINARY), target(root, MANIFEST)
    config = target(Path('/'), str(args.config.absolute()).lstrip('/'))
    owned = json.loads(manifest.read_text())
    if owned[BINARY] != sha(binary.read_bytes()):
        raise RuntimeError('installed binary differs from ownership manifest')
    defaults = tomllib.loads((ROOT / 'config/default.toml').read_text())
    data = tomllib.loads(config.read_text()) if config.exists() else defaults
    bindings = data.setdefault('keybindings', {})
    # Replace the requested controls; retain unrelated custom working bindings.
    for key, action in [('Super+Button2', 'pan_camera'), ('Super+ScrollUp', 'zoom_in'),
                        ('Super+ScrollDown', 'zoom_out')]:
        if bindings.get(key) == action:
            del bindings[key]
    for key, value in defaults['keybindings'].items():
        if value not in ('spawn_terminal', 'spawn_launcher', 'close_window', 'exit'):
            bindings[key] = value
    data.setdefault('camera', {})['diagnostics'] = True
    dest.mkdir(parents=True, mode=0o700)
    (dest / 'binary').write_bytes(args.binary.read_bytes())
    (dest / 'binary').chmod(0o755)
    (dest / 'config.toml').write_text(dump_toml(data))
    subprocess.run([str(dest / 'binary'), '--check-config', '--config', str(dest / 'config.toml')], check=True)
    (dest / 'backup').mkdir(mode=0o700)
    records = {}
    for name, path in [('binary', binary), ('manifest', manifest), ('config.toml', config)]:
        records[name] = {'path': str(path), 'before': snapshot(path)}
        if path.exists():
            (dest / 'backup' / name).write_bytes(path.read_bytes())
    next_manifest = dict(owned)
    next_manifest[BINARY] = sha((dest / 'binary').read_bytes())
    (dest / 'manifest').write_text(json.dumps(next_manifest, indent=2) + '\n')
    owner = config.stat() if config.exists() else config.parent.stat() if config.parent.exists() else Path.home().stat()
    plan = {'root': str(root), 'files': records, 'config_owner': [owner.st_uid, owner.st_gid],
            'after': {name: sha((dest / name).read_bytes()) for name in records}}
    (dest / 'plan.json').write_text(json.dumps(plan, indent=2) + '\n')
    for path in (dest / 'backup').iterdir():
        path.chmod(0o600)
    print(f'Review: {dest}\nPlan SHA-256: {sha((dest / "plan.json").read_bytes())}')


def apply_or_rollback(args):
    review = args.review.absolute()
    raw = (review / 'plan.json').read_bytes()
    if sha(raw) != args.sha256:
        raise RuntimeError('plan SHA-256 mismatch')
    plan = json.loads(raw)
    root = Path(plan['root'])
    if root == Path('/') and os.geteuid() != 0:
        raise RuntimeError('apply/rollback of installed binary requires sudo')
    if root == Path('/') and subprocess.run(['pgrep', '-x', 'rustwood-wm'], stdout=subprocess.DEVNULL).returncode == 0:
        raise RuntimeError('exit all Rustwood sessions before apply/rollback')
    # Only the compositor, its checksum manifest, and the reviewed user TOML.
    files = plan['files']
    if files['binary']['path'] != str(root / BINARY) or files['manifest']['path'] != str(root / MANIFEST):
        raise RuntimeError('unexpected system paths')
    config = Path(files['config.toml']['path'])
    if config.name != 'config.toml' or config.parent.name != 'rustwood-wm':
        raise RuntimeError('unexpected user configuration path')
    # Read and validate all files before the first mutation.
    payload = {}
    for name, record in files.items():
        path = target(Path('/'), record['path'].lstrip('/'))
        current = snapshot(path)
        expected = record['before'] if args.action == 'apply' else {'sha256': plan['after'][name]}
        if (current is None) != (expected is None) or (current and current['sha256'] != expected['sha256']):
            raise RuntimeError(f'{path} changed since review/update; refusing to overwrite')
        source = review / name if args.action == 'apply' else review / 'backup' / name
        meta = record['before']
        data = source.read_bytes() if args.action == 'apply' or meta else None
        expected_sha = plan['after'][name] if args.action == 'apply' else meta['sha256'] if meta else None
        if data is not None and sha(data) != expected_sha:
            raise RuntimeError(f'corrupt reviewed payload: {source}')
        mode = meta['mode'] if meta else 0o600
        # Preserve ownership as observed at application time: preparation may
        # run in a user namespace that maps root to overflow uid 65534.
        uid, gid = (current['uid'], current['gid']) if current else plan['config_owner']
        payload[name] = (path, data, mode, uid, gid, current)
    if args.action == 'apply':
        subprocess.run([str(review / 'binary'), '--check-config', '--config', str(review / 'config.toml')], check=True)
    changed = []
    try:
        for name, (path, data, mode, uid, gid, current) in payload.items():
            old = path.read_bytes() if current else None
            changed.append((path, old, current))
            if data is None:
                path.unlink(missing_ok=True)
            else:
                if not path.parent.exists():
                    path.parent.mkdir(parents=True, mode=0o700)
                    os.chown(path.parent, uid, gid)
                atomic(path, data, mode)
                os.chown(path, uid, gid)
    except BaseException:
        for path, old, meta in reversed(changed):
            if old is None:
                path.unlink(missing_ok=True)
            else:
                atomic(path, old, meta['mode'])
                os.chown(path, meta['uid'], meta['gid'])
        raise
    print(f'{args.action}: binary, ownership manifest and user TOML updated; backup preserved in {review / "backup"}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=['prepare', 'apply', 'rollback'])
    parser.add_argument('--review', type=Path, required=True)
    parser.add_argument('--sha256')
    parser.add_argument('--binary', type=Path, default=ROOT / 'build-release/rustwood-wm')
    parser.add_argument('--root', type=Path, default=Path('/'), help='staging root for regression tests')
    user_home = Path(pwd.getpwuid(int(os.environ.get('SUDO_UID', os.getuid()))).pw_dir)
    parser.add_argument('--config', type=Path, default=Path(os.environ.get('XDG_CONFIG_HOME', str(user_home / '.config'))) / 'rustwood-wm/config.toml')
    args = parser.parse_args()
    try:
        if args.action == 'prepare':
            prepare(args)
        elif not args.sha256:
            parser.error('--sha256 of the reviewed plan is required')
        else:
            apply_or_rollback(args)
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
        sys.exit(str(error))


if __name__ == '__main__':
    main()

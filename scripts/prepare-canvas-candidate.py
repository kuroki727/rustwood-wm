#!/usr/bin/env python3
"""Freeze built candidates and test evidence inside local/, without installing."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parent.parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--dest', type=Path, default=ROOT / 'local/infinite-canvas-candidate')
args = parser.parse_args()
dest = args.dest.resolve()
if not dest.is_relative_to(ROOT / 'local'):
    parser.error('destination must be inside this repository local/ directory')
if dest.exists():
    parser.error('destination exists; choose another --dest to preserve the previous candidate')
for build, expected in [('build-debug', 'debug'), ('build-release', 'release')]:
    options = json.loads((ROOT / build / 'meson-info/intro-buildoptions.json').read_text())
    assert any(o['name'] == 'buildtype' and o['value'] == expected for o in options)
    subprocess.run([str(ROOT / build / 'rustwood-wm'), '--check-config', '--config',
                    str(ROOT / 'config/default.toml')], check=True)
dest.mkdir(parents=True)
for source, target in [
    ('build-debug/rustwood-wm', 'bin/rustwood-wm-debug'),
    ('build-release/rustwood-wm', 'bin/rustwood-wm-release'),
    ('config/default.toml', 'config/default.toml'),
    ('scripts/run_nested.py', 'scripts/run_nested.py'),
    ('docs/infinite-canvas.md', 'README.md'),
]:
    path = dest / target
    path.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(ROOT / source, path)
launcher = dest / 'run-nested.sh'
launcher.write_text('''#!/bin/sh
set -eu
candidate=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
export RUSTWOOD_BINARY="${RUSTWOOD_BINARY:-$candidate/bin/rustwood-wm-debug}"
exec python3 "$candidate/scripts/run_nested.py" "$@"
''')
launcher.chmod(0o755)
for build in ('build-debug', 'build-release', 'build-address', 'build-undefined'):
    source = ROOT / build / 'meson-logs/testlog.txt'
    if source.exists():
        target = dest / 'test-logs' / f'{build}.txt'
        target.parent.mkdir(exist_ok=True)
        shutil.copy2(source, target)
extra = ROOT / 'build-address/meson-logs/asan-lifecycle-no-lsan.txt'
if extra.exists():
    shutil.copy2(extra, dest / 'test-logs/asan-lifecycle-no-lsan.txt')
files = [p for p in dest.rglob('*') if p.is_file()]
manifest = {'base_commit': subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT,
                                                   text=True).strip(),
            'source_is_working_tree': True,
            'files': {str(p.relative_to(dest)): hashlib.sha256(p.read_bytes()).hexdigest()
                      for p in sorted(files)}}
(dest / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
print(dest)
print(f'Run from an existing Wayland session: {dest / "run-nested.sh"}')

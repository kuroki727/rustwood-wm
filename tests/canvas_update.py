#!/usr/bin/env python3
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parent.parent
binary = Path(sys.argv[1]).resolve()
script = ROOT / 'scripts/update-canvas-session.py'

def run(*args, ok=True):
    p = subprocess.run([sys.executable, str(script), *map(str, args)], capture_output=True, text=True)
    assert (p.returncode == 0) == ok, p.stdout + p.stderr
    return p

with tempfile.TemporaryDirectory(prefix='rustwood-update-') as temporary:
    base = Path(temporary)
    for existing in (False, True):
        stage = base / str(existing)
        installed = stage / 'usr/local/libexec/rustwood-wm'
        installed.parent.mkdir(parents=True)
        old_binary = binary.read_bytes() + b'old-build'
        installed.write_bytes(old_binary)
        installed.chmod(0o755)
        manifest = stage / 'usr/local/share/rustwood-wm/session-files.json'
        manifest.parent.mkdir(parents=True)
        manifest.write_text(json.dumps({'usr/local/libexec/rustwood-wm': hashlib.sha256(old_binary).hexdigest()}))
        config = stage / 'home/user/.config/rustwood-wm/config.toml'
        config.parent.mkdir(parents=True)
        old_config = b'[general]\nterminal = "custom-terminal"\n[keybindings]\n"Ctrl+Return" = "spawn_terminal"\n"Super+Tab" = "cycle_focus"\n'
        if existing:
            config.write_bytes(old_config)
            config.chmod(0o640)
        sentinel = stage / 'sddm-niri-sentinel'
        sentinel.write_text('retain')
        review = base / ('review-' + str(existing))
        run('prepare', '--root', stage, '--binary', binary, '--config', config, '--review', review)
        assert installed.read_bytes() == old_binary
        plan_hash = hashlib.sha256((review / 'plan.json').read_bytes()).hexdigest()
        import tomllib
        merged = tomllib.loads((review / 'config.toml').read_text())
        assert merged['camera']['diagnostics']
        assert merged['keybindings']['Alt+Button1'] == 'pan_camera'
        assert merged['keybindings']['Super+F'] == 'fullscreen'
        if existing:
            assert merged['general']['terminal'] == 'custom-terminal'
            assert merged['keybindings']['Ctrl+Return'] == 'spawn_terminal'
        run('apply', '--review', review, '--sha256', '0' * 64, ok=False)
        installed.write_bytes(b'changed externally')
        run('apply', '--review', review, '--sha256', plan_hash, ok=False)
        installed.write_bytes(old_binary)
        run('apply', '--review', review, '--sha256', plan_hash)
        assert installed.read_bytes() == binary.read_bytes()
        assert config.read_bytes() == (review / 'config.toml').read_bytes()
        if existing:
            assert config.stat().st_mode & 0o777 == 0o640
        run('rollback', '--review', review, '--sha256', plan_hash)
        assert installed.read_bytes() == old_binary
        assert config.read_bytes() == old_config if existing else not config.exists()
        assert sentinel.read_text() == 'retain'
print('canvas update: review, merge, tamper/stale guards, staged apply and exact rollback: OK')

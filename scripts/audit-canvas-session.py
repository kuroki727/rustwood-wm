#!/usr/bin/env python3
"""Read-only installed/candidate evidence. Run inside the SDDM session as well."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tomllib

root = Path(__file__).resolve().parent.parent
config = Path(os.environ.get('XDG_CONFIG_HOME', str(Path.home() / '.config'))) / 'rustwood-wm/config.toml'
paths = [Path('/usr/share/wayland-sessions/rustwood-wm.desktop'),
         Path('/usr/local/bin/rustwood-session'), Path('/usr/local/libexec/rustwood-wm'),
         Path('/usr/local/share/rustwood-wm/session-files.json'),
         root / 'build-release/rustwood-wm', root / 'config/default.toml', config]
result = {'XDG_CONFIG_HOME': os.environ.get('XDG_CONFIG_HOME'), 'effective_config': str(config),
          'config_source': 'TOML' if config.exists() else 'built-in defaults', 'files': {}, 'processes': []}
for path in paths:
    item = {'exists': path.exists()}
    if path.exists():
        data = path.read_bytes()
        item.update(path=str(path.resolve()), sha256=hashlib.sha256(data).hexdigest(), size=len(data))
        if path.name == 'rustwood-wm':
            p = subprocess.run([str(path), '--version'], capture_output=True, text=True)
            item['version'] = p.stdout.strip()
        elif path.suffix == '.desktop' or path.name == 'rustwood-session':
            item['content'] = data.decode()
        elif path.suffix == '.toml':
            item['parsed'] = tomllib.loads(data.decode())
    result['files'][str(path)] = item
for proc in Path('/proc').iterdir():
    if not proc.name.isdigit():
        continue
    try:
        if (proc / 'comm').read_text().strip() != 'rustwood-wm':
            continue
        binary = proc / 'exe'
        env = (proc / 'environ').read_bytes().split(b'\0')
        result['processes'].append({'pid': int(proc.name), 'exe': str(binary.resolve()),
            'sha256': hashlib.sha256(binary.read_bytes()).hexdigest(),
            'argv': (proc / 'cmdline').read_bytes().decode().split('\0'),
            'config_environment': [x.decode() for x in env if x.startswith((b'HOME=', b'XDG_CONFIG_HOME='))]})
    except (OSError, PermissionError):
        pass
print(json.dumps(result, indent=2, ensure_ascii=False))

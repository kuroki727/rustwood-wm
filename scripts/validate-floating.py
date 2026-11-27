#!/usr/bin/env python3
"""Strict build/client/sanitizer matrix; failures and skips never authorize installation."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parent.parent


def sources():
    paths = []
    for directory in ('src', 'include', 'config', 'session', 'scripts', 'tests', 'third_party'):
        paths.extend(p for p in (ROOT / directory).rglob('*')
                     if p.is_file() and '__pycache__' not in p.parts)
    paths.extend(ROOT / p for p in ('meson.build', 'meson_options.txt'))
    return {str(p.relative_to(ROOT)): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in sorted(paths)}


def run(command, log, env=None, timeout=None):
    print(' '.join(map(str, command)), flush=True)
    print(json.dumps({'command': list(map(str, command))}), file=log, flush=True)
    try:
        p = subprocess.run(command, cwd=ROOT, env=env, stdout=log,
                           stderr=subprocess.STDOUT, timeout=timeout)
        code = p.returncode
    except (OSError, subprocess.TimeoutExpired) as error:
        print(f'{type(error).__name__}: {error}', file=log, flush=True)
        code = 124 if isinstance(error, subprocess.TimeoutExpired) else 127
    print(json.dumps({'returncode': code}), file=log, flush=True)
    return code


def matrix(directory, kind, selected=()):
    build = f'build-floating-{kind}'
    env = os.environ.copy()
    # Explicit, recorded options: callers cannot accidentally disable leak/UB checks.
    env['ASAN_OPTIONS'] = 'halt_on_error=1:abort_on_error=1:detect_leaks=1'
    env['UBSAN_OPTIONS'] = 'halt_on_error=1:abort_on_error=1:print_stacktrace=1'
    env.pop('LSAN_OPTIONS', None)  # No inherited suppressions.
    setup = ['meson', 'setup', build]
    if (ROOT / build / 'build.ninja').exists():
        setup.append('--reconfigure')
    setup += [f'--buildtype={kind if kind in ("debug", "release") else "debug"}',
              f'-Db_sanitize={kind if kind in ("address", "undefined") else "none"}',
              '-Db_ndebug=false']
    commands = [('setup', setup), ('compile', ['meson', 'compile', '-C', build]),
                ('test', ['meson', 'test', '-C', build, '--print-errorlogs',
                          '--max-lines', '0', '--num-processes', '1'])]
    if selected:
        commands[-1][1].extend(selected)
    stages = {}
    (directory / f'{kind}-tests.json').unlink(missing_ok=True)
    with (directory / f'{kind}.log').open('w') as log:
        for stage, command in commands:
            stages[stage] = run(command, log, env=env)
            if stages[stage]:
                break
    # Never reuse a stale journal when setup or compilation did not reach tests.
    rows = []
    journal = ROOT / build / 'meson-logs/testlog.json'
    if 'test' in stages and journal.exists():
        rows = [json.loads(line) for line in journal.read_text().splitlines()]
        # Retain untruncated output without copying the user's environment.
        public_rows = [{k: v for k, v in row.items() if k != 'env'} for row in rows]
        (directory / f'{kind}-tests.json').write_text(json.dumps(public_rows, indent=2) + '\n')
    expected = []
    if stages.get('setup') == 0:
        expected = json.loads(subprocess.check_output(
            ['meson', 'introspect', build, '--tests'], cwd=ROOT, text=True))
    available_names = {row['name'] for row in expected}
    expected_names = set(selected) if selected else available_names
    names = {row['name'].split(':', 1)[-1] for row in rows}
    # Meson prefixes names with project/suite. Length and names must both agree.
    passed = (stages.get('test') == 0 and bool(expected_names) and expected_names <= available_names
              and len(rows) == len(expected_names) and names == expected_names
              and all(row.get('result') == 'OK' for row in rows))
    result = dict(passed=passed, stages=stages, tests=len(rows), selected=list(selected),
                  results={row['name']: row.get('result') for row in rows})
    print(f'{kind}: ' + ('PASS' if passed else f'INCOMPLETE/FAIL; see {directory / (kind + ".log")}'), flush=True)
    return result


def main():
    directory = ROOT / 'local/redesign/external'
    if directory.exists() and any(directory.iterdir()):
        history = ROOT / 'local/redesign/external-history' / f'run-{time.time_ns()}'
        shutil.copytree(directory, history)
        print(f'Previous evidence preserved: {history}', flush=True)
        # A previous successful receipt must never survive an interrupted new run.
        (directory / 'receipt.json').unlink(missing_ok=True)
    directory.mkdir(parents=True, exist_ok=True, mode=0o700)
    directory.chmod(0o700)
    before = sources()
    results = {kind: matrix(directory, kind) for kind in ('debug', 'release', 'address', 'undefined')}
    release_ok = results['release']['stages'].get('compile') == 0
    nested = [sys.executable, str(ROOT / 'tests/runtime.py'),
              str(ROOT / 'build-floating-release/rustwood-wm'),
              str(ROOT / 'build-floating-release/smoke-client'),
              str(ROOT / 'build-floating-release/lock-client'), '--nested']
    with (directory / 'nested.log').open('w') as log:
        code = run(nested, log, timeout=90) if release_ok else 125
    results['nested'] = dict(passed=code == 0, returncode=code)
    for hz in (60, 144):
        with (directory / f'idle-{hz}.log').open('w') as log:
            code = run([str(ROOT / 'build-floating-release/idle-benchmark'), str(hz)],
                       log, timeout=15) if release_ok else 125
        results[f'idle-{hz}'] = dict(passed=code == 0, returncode=code)
    # Supplemental localization, never a replacement for the failing default tests.
    diagnostics = {}
    if results['address']['stages'].get('compile') == 0:
        env = dict(os.environ, ASAN_OPTIONS='halt_on_error=1:abort_on_error=1:detect_leaks=1')
        env.pop('LSAN_OPTIONS', None)
        with (directory / 'driver-repeated.log').open('w') as log:
            diagnostics['repeated'] = run([sys.executable, str(ROOT / 'tests/lsan_scope.py'), str(ROOT / 'build-floating-address/wlroots-renderer-probe'),
                                           '--repeat', '3'], log, env=env, timeout=45)
        with (directory / 'driver-renderer-first.log').open('w') as log:
            diagnostics['renderer_first'] = run([sys.executable, str(ROOT / 'tests/lsan_scope.py'), str(ROOT / 'build-floating-address/wlroots-renderer-probe'),
                                                 '--renderer-first'], log, env=env, timeout=30)
        mesa = Path('/usr/share/glvnd/egl_vendor.d/50_mesa.json')
        if mesa.exists():
            with (directory / 'driver-mesa-only.log').open('w') as log:
                diagnostics['mesa_only'] = run([sys.executable, str(ROOT / 'tests/lsan_scope.py'), str(ROOT / 'build-floating-address/wlroots-renderer-probe')],
                    log, env=dict(env, __EGL_VENDOR_LIBRARY_FILENAMES=str(mesa)), timeout=30)
    changed = before != sources()
    binary = ROOT / 'build-floating-release/rustwood-wm'
    passed = not changed and all(r['passed'] for r in results.values())
    # Supplemental failures also remain visible and block the receipt.
    passed &= all(code == 0 for code in diagnostics.values())
    receipt = dict(timestamp=time.time(), sources=before, results=results,
                   driver_diagnostics=diagnostics, sources_changed=changed, passed=passed,
                   binary_sha256=hashlib.sha256(binary.read_bytes()).hexdigest() if release_ok else None)
    temporary = directory / 'receipt.tmp'
    temporary.write_text(json.dumps(receipt, indent=2) + '\n')
    temporary.replace(directory / 'receipt.json')
    print(f'Receipt: {directory / "receipt.json"}; passed={passed}', flush=True)
    return 0 if passed else 1


if __name__ == '__main__':
    raise SystemExit(main())

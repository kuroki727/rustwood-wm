#!/usr/bin/env python3
"""Verify the repaired Release candidate; optionally install and publish it.
Release and ASan run their complete mandatory suite. Debug/UBSan rerun the two
changed lifecycle/integration paths. No physical DRM, SDDM-login or T480 tests.
"""
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time

ROOT=Path(__file__).resolve().parent.parent
sys.path.insert(0,str(ROOT/'scripts'))

def module(name,path):
    spec=importlib.util.spec_from_file_location(name,path)
    result=importlib.util.module_from_spec(spec);spec.loader.exec_module(result)
    return result

v=module('validation',ROOT/'scripts/validate-floating.py')


def write_acceptance(directory, receipt):
    code_sha=subprocess.check_output(['git','rev-parse','HEAD'],cwd=ROOT,text=True).strip()
    rows=[]
    for kind,result in receipt['results'].items():
        counts={state:sum(v==state for v in result.get('results',{}).values()) for state in ('OK','FAIL','SKIP')}
        scope=', '.join(result.get('selected',[])) or ('complete suite' if 'tests' in result else 'real Wayland/GPU session')
        rows.append(f"| {kind} | {scope} | {result.get('tests','—')} | {counts['OK']} | {counts['FAIL']} | {counts['SKIP']} |")
    measurements=[]
    for line in (directory/'nested.log').read_text().splitlines():
        if line.startswith('{'):
            try:
                value=json.loads(line)
                if value.get('mode') in ('nested','nested-startup'):measurements.append(value)
            except json.JSONDecodeError:pass
    installed=directory/'installation.json'
    installation=json.loads(installed.read_text()) if installed.exists() else {'installed':False}
    body=f"""# Accepted floating Release

Generated from a successful current-source receipt at {time.strftime('%Y-%m-%d %H:%M:%S UTC',time.gmtime(receipt['timestamp']))}.
Code commit: `{code_sha}`. Release SHA-256: `{receipt['binary_sha256']}`.

| Build | Scope | Tests | PASS | FAIL | SKIP |
| --- | --- | ---: | ---: | ---: | ---: |
"""+'\n'.join(rows)+"""

Release and ASan ran the complete mandatory suite. Debug and UBSan reran the
changed scene-lifetime and real-client runtime integration paths. Nested tested
the same Release with actual Wayland/X11 clients, lock/crash/recovery, IPC/reload,
workspace/state changes, idle counters and clean shutdown. LSan remained enabled;
the exact documented external Mesa leak is excepted only in the two isolated
renderer probes. See [exception scope](lsan-egl-exception.md).

Actual nested process measurements (RSS includes graphics-driver memory; percent
CPU refers to one core, sampled for three seconds):

```json
"""+json.dumps(measurements,indent=2)+"\n```\n\n"
    body+='Installation: '+('verified installed bytes' if installation['installed'] else 'not requested')+'.\n'
    if installation['installed']:
        body+=f"Binary: `{installation['binary']}`. Session: `{installation['desktop']}`.\n\nRollback: `{installation['rollback']}`.\n"
    body+='\nUnverified hardware/session scenarios: '+', '.join(receipt['unverified'])+'.\n'
    body+='No SDDM settings, Niri, Island or Chroma were modified; the current session was not restarted.\n'
    (ROOT/'docs/acceptance.md').write_text(body)
    readme=ROOT/'README.md';text=readme.read_text();start=text.index('**Status:**');end=text.index('\n\n## Build',start)
    text=text[:start]+"**Status:** floating Release validated with real clients and a nested session.\nSee [acceptance results and measured limits](docs/acceptance.md) and the\n[scoped external EGL exception](docs/lsan-egl-exception.md). Physical DRM/T480\nvalidation remains separate; other installed sessions are unchanged."+text[end:]
    readme.write_text(text)
    subprocess.run(['git','add','README.md','docs/acceptance.md'],cwd=ROOT,check=True)
    subprocess.run(['git','commit','-m','Record validated floating Release and installation'],cwd=ROOT,check=True)


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--install',action='store_true')
    p.add_argument('--publish',action='store_true')
    args=p.parse_args()
    directory=ROOT/'local/redesign/external'
    if directory.exists() and any(directory.iterdir()):
        history=ROOT/'local/redesign/external-history'/f'pre-accept-{time.time_ns()}'
        shutil.copytree(directory,history)
        print(f'Previous evidence: {history}',flush=True)
    directory.mkdir(parents=True,exist_ok=True,mode=0o700);directory.chmod(0o700)
    (directory/'receipt.json').unlink(missing_ok=True)
    before=v.sources()
    results={}
    for kind in ('release','address','debug','undefined'):
        selected=() if kind in ('release','address') else ('scene-lifetime','runtime-integration')
        results[kind]=v.matrix(directory,kind,selected)
    release_compiled=results['release']['stages'].get('compile')==0
    nested=[sys.executable,str(ROOT/'tests/runtime.py'),str(ROOT/'build-floating-release/rustwood-wm'),
            str(ROOT/'build-floating-release/smoke-client'),str(ROOT/'build-floating-release/lock-client'),'--nested']
    with (directory/'nested.log').open('w') as log:
        code=v.run(nested,log,timeout=90) if release_compiled else 125
    results['nested']=dict(passed=code==0,returncode=code)
    binary=ROOT/'build-floating-release/rustwood-wm'
    passed=before==v.sources() and all(r['passed'] for r in results.values())
    receipt=dict(timestamp=time.time(),sources=before,results=results,passed=passed,
                 validation_scope='Release+ASan full; Debug+UBSan changed lifecycle/integration; Release nested',
                 unverified=['physical DRM/scanout','physical 60/144 Hz and mixed DPI','SDDM login','T480','suspend/VT'],
                 lsan_exception='Exact Mesa EGL report, two isolated renderer probes only; docs/lsan-egl-exception.md',
                 binary_sha256=hashlib.sha256(binary.read_bytes()).hexdigest() if release_compiled else None)
    temporary=directory/'receipt.tmp';temporary.write_text(json.dumps(receipt,indent=2)+'\n');temporary.replace(directory/'receipt.json')
    print(f'Candidate receipt passed={passed}: {directory/"receipt.json"}',flush=True)
    if not passed:
        print('No installation or publication performed.',flush=True);return 1
    if args.install:
        upgrade=module('upgrade',ROOT/'scripts/upgrade-floating.py')
        old=set((ROOT/'local/redesign').glob('upgrade-*'))
        upgrade.prepare(argparse.Namespace(config=str(Path.home()/'.config/rustwood-wm/config.toml')))
        candidates=set((ROOT/'local/redesign').glob('upgrade-*'))-old
        assert len(candidates)==1,candidates
        candidate=candidates.pop()
        print(f'Installing the verified bytes. Backup and rollback: {candidate}',flush=True)
        command=[sys.executable,str(ROOT/'scripts/upgrade-floating.py'),'apply',str(candidate)]
        if os.geteuid()!=0:command.insert(0,'sudo')
        subprocess.run(command,cwd=ROOT,check=True)
        installed=Path('/usr/local/libexec/rustwood-wm')
        assert hashlib.sha256(installed.read_bytes()).hexdigest()==receipt['binary_sha256']
        (directory/'installation.json').write_text(json.dumps(dict(installed=True,binary=str(installed),
            desktop='/usr/share/wayland-sessions/rustwood-wm.desktop',backup=str(candidate),
            rollback=f'sudo {candidate}/rollback.sh',binary_sha256=receipt['binary_sha256']),indent=2)+'\n')
    if args.publish:
        # Publish only committed and verified source, without merging or rewriting others' work.
        assert not subprocess.check_output(['git','status','--porcelain'],cwd=ROOT,text=True),'commit source changes before publishing'
        assert subprocess.check_output(['git','branch','--show-current'],cwd=ROOT,text=True).strip()=='main'
        write_acceptance(directory,receipt)
        env=dict(os.environ,GIT_TERMINAL_PROMPT='0')
        subprocess.run(['git','fetch','origin'],cwd=ROOT,env=env,check=True)
        subprocess.run(['git','merge-base','--is-ancestor','origin/main','HEAD'],cwd=ROOT,check=True)
        subprocess.run(['git','push','origin','HEAD:main'],cwd=ROOT,env=env,check=True)
        sha=subprocess.check_output(['git','rev-parse','HEAD'],cwd=ROOT,text=True).strip()
        remote=subprocess.check_output(['git','ls-remote','origin','refs/heads/main'],cwd=ROOT,env=env,text=True).split()[0]
        assert sha==remote,(sha,remote)
        (directory/'publication.json').write_text(json.dumps(dict(published=True,sha=sha,
            url=f'https://github.com/kuroki727/rustwood-wm/commit/{sha}'),indent=2)+'\n')
        print(f'Published: https://github.com/kuroki727/rustwood-wm/commit/{sha}',flush=True)
    return 0


if __name__=='__main__':
    raise SystemExit(main())

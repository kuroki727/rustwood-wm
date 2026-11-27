#!/usr/bin/env python3
"""Full local verification. Produces a receipt only when no test is skipped."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import time
ROOT=Path(__file__).resolve().parent.parent

def sources():
    paths=[]
    for directory in ('src','include','config','session','scripts','tests','third_party'):
        paths.extend(p for p in (ROOT/directory).rglob('*') if p.is_file() and '__pycache__' not in p.parts)
    paths.extend(ROOT/p for p in ('meson.build','meson_options.txt'))
    return {str(p.relative_to(ROOT)):hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(paths)}

def main():
    directory=ROOT/'local/redesign/external';directory.mkdir(parents=True,exist_ok=True)
    before=sources()
    results={};failed=False
    for kind in ('debug','release','address','undefined'):
        build=f'build-floating-{kind}'
        env=os.environ.copy()
        if kind=='address':env['ASAN_OPTIONS']='halt_on_error=1:abort_on_error=1:detect_leaks=1'
        if kind=='undefined':env['UBSAN_OPTIONS']='halt_on_error=1:abort_on_error=1:print_stacktrace=1'
        commands=[['meson','setup',build,'--reconfigure'] if (ROOT/build/'build.ninja').exists() else
                  ['meson','setup',build,f'--buildtype={kind if kind in ("debug","release") else "debug"}',f'-Db_sanitize={kind if kind in ("address","undefined") else "none"}'],
                  ['meson','compile','-C',build],['meson','test','-C',build,'--print-errorlogs','--num-processes','1']]
        with (directory/f'{kind}.log').open('w') as log:
            for command in commands:
                print(' '.join(command),flush=True)
                p=subprocess.run(command,cwd=ROOT,env=env,stdout=log,stderr=subprocess.STDOUT)
                if p.returncode:failed=True;break
        journal=ROOT/build/'meson-logs/testlog.json'
        rows=[json.loads(line) for line in journal.read_text().splitlines()] if journal.exists() else []
        expected=json.loads(subprocess.check_output(['meson','introspect',build,'--tests'],cwd=ROOT,text=True))
        passed=not p.returncode and len(rows)==len(expected) and all(row.get('result')=='OK' for row in rows)
        results[kind]=dict(passed=passed,tests=len(rows),results={row['name']:row.get('result') for row in rows})
        failed|=not passed
        print(f'{kind}: '+('PASS' if passed else f'INCOMPLETE/FAIL; see {directory / (kind+".log")}'),flush=True)
    nested=[sys.executable,str(ROOT/'tests/runtime.py'),str(ROOT/'build-floating-release/rustwood-wm'),str(ROOT/'build-floating-release/smoke-client'),str(ROOT/'build-floating-release/lock-client'),'--nested']
    with (directory/'nested.log').open('w') as log:
        p=subprocess.run(nested,cwd=ROOT,stdout=log,stderr=subprocess.STDOUT)
    results['nested']=dict(passed=p.returncode==0);failed|=p.returncode!=0
    for hz in (60,144):
        with (directory/f'idle-{hz}.log').open('w') as log:
            p=subprocess.run([str(ROOT/'build-floating-release/idle-benchmark'),str(hz)],cwd=ROOT,stdout=log,stderr=subprocess.STDOUT)
        failed|=p.returncode!=0
    assert before==sources(),'source files changed during validation; run again'
    receipt=dict(timestamp=time.time(),sources=before,results=results,passed=not failed, binary_sha256=hashlib.sha256((ROOT/'build-floating-release/rustwood-wm').read_bytes()).hexdigest())
    (directory/'receipt.json').write_text(json.dumps(receipt,indent=2)+'\n')
    print(f'Receipt: {directory/"receipt.json"}',flush=True)
    return 1 if failed else 0
if __name__=='__main__':raise SystemExit(main())

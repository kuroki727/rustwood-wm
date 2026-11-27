#!/usr/bin/env python3
"""Regressions for socket selection and failure reporting; no real socket bind needed."""
import subprocess
import tempfile
from pathlib import Path
from unittest.mock import patch
import stat
from support import child_diagnostics, wayland_sockets
with tempfile.TemporaryDirectory() as tmp:
    root=Path(tmp)
    for name in ('rustwood-123-0.ipc','rustwood-123-0.lock','rustwood-123-0','rustwood-123-1','rustwood-123-not-a-display','rustwood-999-0'):
        (root/name).touch()
    original=Path.stat
    def pretend_socket(p,*args,**kwargs):
        result=original(p,*args,**kwargs)
        class Entry:
            st_mode=stat.S_IFSOCK if p.name!='rustwood-123-1' else stat.S_IFREG
        return Entry()
    with patch.object(Path,'stat',pretend_socket):
        assert [p.name for p in wayland_sockets(root,123)]==['rustwood-123-0']
    child=subprocess.Popen(['python3','-c','import sys;print("original failure",file=sys.stderr);sys.exit(7)'],
        stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
    result=child.communicate(timeout=5)
    assert child.returncode==7 and child.stderr.closed
    assert child_diagnostics(child,{child.pid:result})=='original failure\n'
    assert child_diagnostics(child,{})==''
print('PASS: exact Wayland socket selection, IPC/lock/foreign/regular-file rejection, closed stderr and preserved diagnostics')

# Validate build/receipt decisions without needing compositor sockets or actual builds.
import importlib.util
import json
spec=importlib.util.spec_from_file_location('validation',Path(__file__).resolve().parent.parent/'scripts/validate-floating.py')
v=importlib.util.module_from_spec(spec);spec.loader.exec_module(v)
with tempfile.TemporaryDirectory() as tmp:
    root=Path(tmp);out=root/'logs';out.mkdir()
    journal=root/'build-floating-address/meson-logs/testlog.json'
    journal.parent.mkdir(parents=True)
    expected=[{'name':'unit'},{'name':'headless-smoke'}]
    rows=[{'name':'rustwood-wm:unit','result':'OK'}, {'name':'rustwood-wm:headless-smoke','result':'OK'}]
    commands=[];setup_fail=False
    def fake_run(command,log,env=None,timeout=None):
        commands.append(command)
        assert 'detect_leaks=1' in env['ASAN_OPTIONS'] and 'LSAN_OPTIONS' not in env
        if command[:2]==['meson','setup']:return 1 if setup_fail else 0
        if command[:2]==['meson','test']:
            journal.write_text('\n'.join(json.dumps(r) for r in rows)+'\n')
        return 0
    with patch.object(v,'ROOT',root),patch.object(v,'run',side_effect=fake_run), \
         patch.object(v.subprocess,'check_output',return_value=json.dumps(expected)):
        assert v.matrix(out,'address')['passed']
        assert '-Db_sanitize=address' in commands[0] and '--buildtype=debug' in commands[0]
        assert '-Db_ndebug=false' in commands[0]
        setup_fail=True
        result=v.matrix(out,'address')
        assert not result['passed'] and result['tests']==0  # Old successful journal is ignored.
        setup_fail=False;rows[1]['result']='SKIP'
        assert not v.matrix(out,'address')['passed']
        rows[1]={'name':'rustwood-wm:unit','result':'OK'}
        assert not v.matrix(out,'address')['passed']  # Duplicate names cannot replace a missing test.
print('PASS: explicit sanitizer/build options; stale, skipped and incomplete journals cannot pass receipt gate')

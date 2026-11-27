#!/usr/bin/env python3
"""Exercise upgrade/rollback with six isolated files; never touch system paths."""
import hashlib
import importlib.util
import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
from unittest.mock import patch
ROOT=Path(__file__).resolve().parent.parent
sys.path.insert(0,str(ROOT/'scripts'))
spec=importlib.util.spec_from_file_location('upgrade',ROOT/'scripts/upgrade-floating.py')
u=importlib.util.module_from_spec(spec);spec.loader.exec_module(u)
def digest(data):return hashlib.sha256(data).hexdigest()
with tempfile.TemporaryDirectory(prefix='rustwood-upgrade-test-') as name:
    root=Path(name);directory=root/'candidate';directory.mkdir()
    receipt=root/'local/redesign/external/receipt.json';receipt.parent.mkdir(parents=True)
    receipt.write_text(json.dumps(dict(passed=True,sources={})))
    files=[]
    for i in range(6):
        target=root/f'target-{i}';before=f'previous-{i}'.encode();after=f'new-{i}'.encode()
        if i!=3:target.write_bytes(before);target.chmod(0o640);(directory/f'before-{i}').write_bytes(before)
        (directory/f'after-{i}').write_bytes(after)
        files.append(dict(target=str(target),before=digest(before) if i!=3 else None,after=digest(after),
            mode=0o600,oldmode=0o640 if i!=3 else None,uid=target.stat().st_uid if i!=3 else None,gid=target.stat().st_gid if i!=3 else None))
    (directory/'plan.json').write_text(json.dumps(dict(files=files,sources={})))
    receipt.write_text(json.dumps(dict(passed=True,sources={},binary_sha256=files[0]['after'])))
    args=SimpleNamespace(directory=str(directory))
    def starting():
        for i,e in enumerate(files):
            p=Path(e['target']);assert u.sha(p)==e['before']
    with patch.object(u,'ROOT',root),patch.object(u.validation,'sources',return_value={}),patch.object(u.subprocess,'run'):
        real=u.atomic;calls=0
        def fail_once(path,data,mode):
            global calls
            calls+=1
            if calls==4:raise OSError('injected write failure')
            return real(path,data,mode)
        with patch.object(u,'atomic',side_effect=fail_once):
            try:u.apply(args)
            except OSError:pass
            else:raise AssertionError('expected injected failure')
        starting()
        u.apply(args)
        for e in files:assert u.sha(Path(e['target']))==e['after']
        Path(files[0]['target']).write_text('administrator edit')
        try:u.apply(args,True)
        except AssertionError:pass
        else:raise AssertionError('rollback overwrote administrator change')
        assert Path(files[1]['target']).read_bytes()==b'new-1'
        Path(files[0]['target']).write_bytes(b'new-0')
        u.apply(args,True);starting()
        for i,e in enumerate(files):
            if i!=3:assert Path(e['target']).stat().st_mode&0o777==0o640
        with patch.object(u.validation,'sources',return_value={'changed':'source'}):
            try:u.apply(args)
            except AssertionError:pass
            else:raise AssertionError('stale source accepted')
        starting()
print('PASS: staged apply, injected-failure rollback, exact restore/removal/modes, modified-file and stale-source refusal')

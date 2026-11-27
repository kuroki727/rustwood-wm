#!/usr/bin/env python3
"""Prepare, apply or roll back a checked upgrade of the existing Rustwood session."""
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import time
import tomllib
ROOT=Path(__file__).resolve().parent.parent
sys.path.insert(0,str(ROOT/'scripts'))
from session_files import atomic
spec=importlib.util.spec_from_file_location('validation',ROOT/'scripts/validate-floating.py')
validation=importlib.util.module_from_spec(spec);spec.loader.exec_module(validation)

def sha(path):return hashlib.sha256(path.read_bytes()).hexdigest() if path.exists() else None

def toml(data):
    lines=[]
    def table(values,prefix=()):
        scalars={k:v for k,v in values.items() if not isinstance(v,dict) and not (isinstance(v,list) and v and isinstance(v[0],dict))}
        if prefix:lines.append('['+'.'.join(json.dumps(k) for k in prefix)+']')
        for k,v in scalars.items():lines.append(json.dumps(k)+' = '+json.dumps(v,ensure_ascii=False))
        lines.append('')
        for k,v in values.items():
            if isinstance(v,dict):table(v,(*prefix,k))
            elif isinstance(v,list) and v and isinstance(v[0],dict):
                for item in v:
                    lines.append('[['+'.'.join(json.dumps(k) for k in (*prefix,k))+']]')
                    for key,value in item.items():lines.append(json.dumps(key)+' = '+json.dumps(value,ensure_ascii=False))
                    lines.append('')
    table(data)
    return '\n'.join(lines)+'\n'

def discover():
    binary=Path('/usr/local/libexec/rustwood-wm')
    launcher=Path('/usr/local/bin/rustwood-session')
    desktop=Path('/usr/share/wayland-sessions/rustwood-wm.desktop')
    assert binary.is_file() and launcher.is_file() and desktop.is_file(),'previous session not found'
    assert 'BINARY = "/usr/local/libexec/rustwood-wm"' in launcher.read_text(),'launcher binary path changed'
    assert 'Exec=/usr/local/bin/rustwood-session\n' in desktop.read_text(),'desktop Exec changed'
    candidates=[]
    for base in ('/usr/share/wayland-sessions','/usr/local/share/wayland-sessions',str(Path.home()/'.local/share/wayland-sessions')):
        for p in Path(base).glob('*.desktop'):
            if 'Name=Rustwood WM\n' in p.read_text():candidates.append(p)
    assert candidates==[desktop],f'ambiguous session entries: {candidates}'
    return binary,launcher,desktop

def prepare(args):
    binary,launcher,desktop=discover()
    candidate=ROOT/'build-floating-release/rustwood-wm'
    options=json.loads((ROOT/'build-floating-release/meson-info/intro-buildoptions.json').read_text())
    assert any(v['name']=='buildtype' and v['value']=='release' for v in options)
    config=Path(args.config).resolve()
    assert config.is_file() and not config.is_symlink()
    old=tomllib.loads(config.read_text());default=tomllib.loads((ROOT/'config/default.toml').read_text())
    old.pop('camera',None)
    old['animations']={'enabled':False}
    removed={'pan_camera','zoom_in','zoom_out','overview','camera_left','camera_right','camera_up','camera_down','camera_home','zoom_reset'}
    bindings={k:v for k,v in old.get('keybindings',{}).items() if v not in removed}
    for k,v in default['keybindings'].items():bindings.setdefault(k,v)
    old['keybindings']=bindings
    directory=ROOT/'local/redesign'/f'upgrade-{time.strftime("%Y%m%d-%H%M%S")}'
    directory.mkdir(mode=0o700,parents=True)
    (directory/'config.toml').write_text(toml(old));(directory/'config.toml').chmod(0o600)
    subprocess.run([str(candidate),'--check-config','--config',str(directory/'config.toml')],check=True)
    subprocess.run(['desktop-file-validate',str(ROOT/'session/rustwood-wm.desktop')],check=True)
    deps=subprocess.run(['ldd',str(candidate)],capture_output=True,text=True,check=True)
    assert 'not found' not in deps.stdout,deps.stdout
    (directory/'dependencies.txt').write_text(deps.stdout)
    files={str(binary):candidate,str(launcher):ROOT/'scripts/rustwood-session',
        str(desktop):ROOT/'session/rustwood-wm.desktop','/usr/local/bin/rustwoodctl':ROOT/'scripts/rustwoodctl',
        str(config):directory/'config.toml'}
    manifest=Path('/usr/local/share/rustwood-wm/session-files.json')
    hashes={str(Path(p).relative_to('/')):hashlib.sha256(src.read_bytes()).hexdigest() for p,src in files.items() if p!=str(config)}
    (directory/'session-files.json').write_text(json.dumps(hashes,indent=2)+'\n')
    files[str(manifest)]=directory/'session-files.json'
    plan={'sources':validation.sources(),'created':time.time(),'files':[]}
    for i,(target,source) in enumerate(files.items()):
        target=Path(target)
        assert not target.is_symlink()
        for parent in target.parents:assert not parent.is_symlink()
        oldmode=target.stat().st_mode&0o777 if target.exists() else None
        olduid=target.stat().st_uid if target.exists() else None
        oldgid=target.stat().st_gid if target.exists() else None
        if target.exists():shutil.copy2(target,directory/f'before-{i}')
        staged=directory/f'after-{i}';shutil.copyfile(source,staged)
        mode=0o600 if target==config else 0o755 if target in (binary,launcher,Path('/usr/local/bin/rustwoodctl')) else 0o644
        plan['files'].append(dict(target=str(target),before=sha(target),after=sha(staged),mode=mode,oldmode=oldmode,uid=olduid,gid=oldgid))
    (directory/'plan.json').write_text(json.dumps(plan,indent=2)+'\n')
    rollback=directory/'rollback.sh'
    rollback.write_text('#!/bin/sh\nset -eu\nexec python3 '+shlex.quote(str(Path(__file__).resolve()))+' rollback '+shlex.quote(str(directory))+'\n')
    rollback.chmod(0o700)
    print(f'Prepared: {directory}\nApply after complete validation: sudo python3 {Path(__file__).resolve()} apply {directory}\nRollback: sudo {rollback}')

def apply(args,rollback=False):
    directory=Path(args.directory).resolve();plan=json.loads((directory/'plan.json').read_text())
    if not rollback:
        assert plan['sources']==validation.sources(),'source changed after preparation; prepare again'
        receipt=json.loads((ROOT/'local/redesign/external/receipt.json').read_text())
        assert receipt['passed'] and receipt['sources']==validation.sources(),'complete external validation receipt required'
        assert receipt['binary_sha256']==plan['files'][0]['after'],'release binary differs from validated bytes'
    files=plan['files']
    metadata=directory/'installed-metadata.json'
    if rollback:
        actual=json.loads(metadata.read_text())
    else:
        actual={e['target']:dict(uid=Path(e['target']).stat().st_uid,gid=Path(e['target']).stat().st_gid,mode=Path(e['target']).stat().st_mode&0o777) if Path(e['target']).exists() else None for e in files}
    for i,entry in enumerate(files):
        target=Path(entry['target']);expected=entry['after' if rollback else 'before']
        assert sha(target)==expected,f'file changed since snapshot: {target}'
        for parent in (target,*target.parents):assert not parent.is_symlink()
        if not rollback:assert sha(directory/f'after-{i}')==entry['after']
        elif entry['before']:assert sha(directory/f'before-{i}')==entry['before']
    if not rollback:atomic(metadata,(json.dumps(actual,indent=2)+'\n').encode(),0o600)
    changed=[]
    try:
        for i,entry in enumerate(files):
            target=Path(entry['target']);source=directory/f'{"before" if rollback else "after"}-{i}'
            if rollback and entry['before'] is None:target.unlink()
            else:
                old=actual[str(target)]
                atomic(target,source.read_bytes(),old['mode'] if rollback else entry['mode'])
                if os.geteuid()==0:
                    if rollback or target==Path(files[4]['target']):os.chown(target,old['uid'],old['gid'])
                    else:os.chown(target,0,0)
            changed.append(i)
        if not rollback:
            subprocess.run(['/usr/local/libexec/rustwood-wm','--check-config','--config',files[4]['target']],check=True)
            subprocess.run(['desktop-file-validate','/usr/share/wayland-sessions/rustwood-wm.desktop'],check=True)
            subprocess.run(['/usr/local/libexec/rustwood-wm','--version'],check=True)
        print('Rolled back' if rollback else 'Installed; existing Rustwood WM entry retained. Current session untouched.')
    except BaseException:
        # Restore the exact starting state of this operation.
        for i in reversed(changed):
            entry=files[i];target=Path(entry['target'])
            previous='after' if rollback else 'before';digest=entry[previous]
            if digest is None:target.unlink(missing_ok=True)
            else:
                old=actual[str(target)]
                atomic(target,(directory/f'{previous}-{i}').read_bytes(),entry['mode'] if rollback else old['mode'])
                if os.geteuid()==0:
                    if not rollback or target==Path(files[4]['target']):os.chown(target,old['uid'],old['gid'])
                    else:os.chown(target,0,0)
        raise

def main():
    p=argparse.ArgumentParser(description=__doc__);sub=p.add_subparsers(dest='command',required=True)
    prep=sub.add_parser('prepare');prep.add_argument('--config',default=str(Path.home()/'.config/rustwood-wm/config.toml'))
    for action in ('apply','rollback'):
        q=sub.add_parser(action);q.add_argument('directory')
    args=p.parse_args()
    if args.command=='prepare':prepare(args)
    else:apply(args,args.command=='rollback')
if __name__=='__main__':main()

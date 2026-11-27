#!/usr/bin/env python3
"""Real socket/IPC/reload/lock/window integration. --nested opens an owned child output."""
import json
import os
from pathlib import Path
import select
import signal
import socket
import subprocess
import sys
import tempfile
import time
from support import child_diagnostics
binary,client,locker=(str(Path(p).resolve()) for p in sys.argv[1:4])
nested='--nested' in sys.argv[4:]
root=Path(__file__).resolve().parent.parent
with tempfile.TemporaryDirectory(prefix='rustwood-runtime-') as tmp:
    d=Path(tmp)
    probe=socket.socket(socket.AF_UNIX)
    try:
        probe.bind(str(d/'probe'))
    except PermissionError:
        print('SKIP real IPC/reload/window/lock integration: sandbox denies Unix bind')
        sys.exit(77)
    finally:
        probe.close()
    config=d/'config.toml'
    original=(root/'config/default.toml').read_text()
    config.write_text(original)
    env=dict(os.environ,XDG_RUNTIME_DIR=tmp,WLR_BACKENDS='wayland' if nested else 'headless')
    env.pop('WAYLAND_SOCKET',None)
    if nested:
        parent=os.environ.get('WAYLAND_DISPLAY')
        if not parent:
            print('SKIP nested: no parent Wayland display');sys.exit(77)
        env['WAYLAND_DISPLAY']=str(Path(os.environ['XDG_RUNTIME_DIR'])/parent)
        env['WLR_WL_OUTPUTS']='2'
        env.pop('WLR_RENDERER',None)
    else:
        env.pop('WAYLAND_DISPLAY',None)
        env.update(WLR_RENDERER='pixman',WLR_HEADLESS_OUTPUTS='2')
    env.pop('DISPLAY',None)
    children=[]
    completed={}
    def collect(child, text=None):
        output=child.communicate(text,timeout=5)
        completed[child.pid]=output
        assert child.returncode==0,(child.args,child.returncode,output)
        return output
    with (d/'compositor.log').open('w+') as log:
        p=subprocess.Popen([binary,'--config',str(config)],env=env,stdout=log,stderr=log)
        children.append(p)
        try:
            path=d/f'rustwood-{p.pid}-0.ipc'
            deadline=time.monotonic()+10
            while not path.exists():
                assert p.poll() is None, log.read()
                assert time.monotonic()<deadline,'startup timeout'
                time.sleep(.01)
            ctl=socket.socket(socket.AF_UNIX,socket.SOCK_DGRAM)
            ctl.settimeout(3);ctl.bind(str(d/'control'));ctl.connect(str(path))
            def command(text):
                ctl.send(text.encode()); reply=ctl.recv(4096).decode()
                assert not reply.startswith('error'),reply
                return reply
            def status():return json.loads(command('status'))
            def until(test):
                deadline=time.monotonic()+5
                while True:
                    s=status()
                    if test(s):return s
                    assert p.poll() is None and time.monotonic()<deadline,s
                    time.sleep(.01)
            startup_rss=int(Path(f'/proc/{p.pid}/statm').read_text().split()[1])*os.sysconf('SC_PAGESIZE')/1048576
            print(json.dumps(dict(mode='nested-startup' if nested else 'headless-startup',rss_mib=startup_rss,clients='none, lazy XWayland not started')),flush=True)
            command('workspace_9');assert status()['workspace']==9
            command('workspace_1');assert status()['workspace']==1
            generation=status()['generation']
            config.write_text(original.replace('border_width = 2','border_width = 3'))
            until(lambda s:s['generation']>generation and not s['reload_pending'])
            generation=status()['generation']
            config.write_text('[general]\nterminal=42\n')
            until(lambda s:not s['reload_ok'] and not s['reload_pending'])
            assert status()['generation']==generation
            temporary=d/'config.new';temporary.write_text(original);temporary.replace(config)
            until(lambda s:s['generation']>generation and not s['reload_pending'])
            generation=status()['generation'];os.kill(p.pid,signal.SIGHUP)
            until(lambda s:s['generation']>generation and not s['reload_pending'])
            app_env=dict(env,WAYLAND_DISPLAY=f'rustwood-{p.pid}-0')
            app=subprocess.Popen([client,'--persistent'],env=app_env,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
            children.append(app)
            assert select.select([app.stdout],[],[],5)[0],'map timeout'
            assert app.stdout.readline().strip()=='mapped'
            until(lambda s:s['windows']==1 and s['visible']==1)
            command('send_to_9');assert status()['visible']==0
            command('workspace_9');assert status()['visible']==1
            command('maximize');command('fullscreen');command('fullscreen');command('maximize')
            command('minimize');assert status()['visible']==0
            command('cycle_focus');assert status()['visible']==1
            command('snap_left');command('snap_right');command('snap_up');command('snap_down')
            command('close_window');collect(app)
            until(lambda s:s['windows']==0)
            xdisplay=status()['xwayland_display']
            assert xdisplay,'lazy XWayland unavailable'
            xprogram=str(Path(client).parent/'x11-client')
            xenv=dict(app_env,DISPLAY=xdisplay)
            # Start the lazy server without creating an application window.
            bootstrap=subprocess.Popen([xprogram,'--connect-only'],env=xenv,
                stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
            children.append(bootstrap);collect(bootstrap)
            baseline=json.loads(command('xinspect'))
            # Let asynchronous XWM bootstrap events settle, while retaining all objects.
            stable=0;deadline=time.monotonic()+5
            while stable<5:
                time.sleep(.02)
                snapshot=json.loads(command('xinspect'))
                stable=stable+1 if snapshot==baseline else 0
                baseline=snapshot
                assert time.monotonic()<deadline,('XWM bootstrap did not settle',baseline)
            assert status()['xvisible']==0,baseline
            print('XWayland initial objects:',json.dumps(baseline),flush=True)
            for iteration in range(3):
                xapp=subprocess.Popen([xprogram],env=xenv,
                    stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
                children.append(xapp)
                until(lambda s:s['xvisible']==1)
                command('send_to_2');assert status()['xvisible']==0
                command('workspace_2');until(lambda s:s['xvisible']==1)
                command('maximize');command('fullscreen');command('fullscreen');command('maximize')
                command('minimize');assert status()['xvisible']==0
                command('cycle_focus');until(lambda s:s['xvisible']==1)
                command('close_window');out,_=collect(xapp)
                window=int(out.splitlines()[0])
                until(lambda s:s['xvisible']==0 and s['xwindows']==len(baseline))
                snapshot=json.loads(command('xinspect'))
                assert all(v['id']!=window for v in snapshot),(window,snapshot)
                assert snapshot==baseline,('X11 objects leaked or changed',baseline,snapshot)
                print(f'X11 lifecycle {iteration+1}: destroyed window {window}; objects restored to baseline',flush=True)
                command('workspace_9')
            for crash in (False,True):
                lock=subprocess.Popen([locker,*(['--crash'] if crash else [])],env=app_env,
                    stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
                children.append(lock)
                assert select.select([lock.stdout],[],[],5)[0],'lock timeout'
                assert lock.stdout.readline().strip()=='locked'
                assert status()['locked']
                ctl.send(b'workspace_1');assert ctl.recv(4096).startswith(b'error: session locked')
                collect(lock,'x')
                until(lambda s:s['locked']==crash)
            # Crash leaves black/input lock; a replacement locker may recover it.
            recovery=subprocess.Popen([locker],env=app_env,stdin=subprocess.PIPE,stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
            children.append(recovery)
            assert select.select([recovery.stdout],[],[],5)[0]
            assert recovery.stdout.readline().strip()=='locked'
            collect(recovery,'x')
            until(lambda s:not s['locked'])
            time.sleep(.2);before=status()
            ticks=lambda:sum(int(v) for v in Path(f'/proc/{p.pid}/stat').read_text().rsplit(')',1)[1].split()[11:13])
            c=ticks();start=time.monotonic();time.sleep(3);elapsed=time.monotonic()-start
            used=(ticks()-c)/os.sysconf('SC_CLK_TCK')
            rss=int(Path(f'/proc/{p.pid}/statm').read_text().split()[1])*os.sysconf('SC_PAGESIZE')/1048576
            after=status()
            assert after['buffer_commits']==before['buffer_commits'],(before,after)
            print(json.dumps(dict(mode='nested' if nested else 'headless',rss_mib=rss,
                seconds=elapsed,cpu_percent_one_core=100*used/elapsed,
                idle_frame_callbacks=after['frames']-before['frames'],idle_buffer_commits=0)))
            p.terminate();exit_code=p.wait(timeout=5)
            assert exit_code==0,('compositor shutdown failed',exit_code)
            ctl.close()
            assert not path.exists(),'IPC socket leaked'
            print('PASS: IPC, 9 workspaces, geometry requests, invalid/atomic/SIGHUP reload, lock/unlock/crash/recovery, idle, cleanup')
        except BaseException:
            log.seek(0);print(log.read(),file=sys.stderr)
            for child in children[1:]:
                diagnostic=child_diagnostics(child,completed)
                if diagnostic: print(diagnostic,file=sys.stderr)
            raise
        finally:
            for child in reversed(children):
                if child.poll() is None:
                    child.terminate()
                    try:child.wait(timeout=3)
                    except subprocess.TimeoutExpired:child.kill();child.wait()

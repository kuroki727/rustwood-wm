"""Small shared helpers; socket discovery never confuses Wayland with IPC."""
import re
import stat

def wayland_sockets(runtime, pid):
    pattern = re.compile(rf"rustwood-{pid}-[0-9]+")
    return sorted(p for p in runtime.glob(f"rustwood-{pid}-*")
                  if pattern.fullmatch(p.name) and stat.S_ISSOCK(p.stat().st_mode))

def child_diagnostics(child, completed):
    if child.pid in completed:
        return completed[child.pid][1] or ""
    stream = child.stderr
    if child.poll() is not None and stream is not None and not stream.closed:
        return stream.read()
    return ""

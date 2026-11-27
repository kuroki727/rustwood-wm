# Floating compositor architecture

Rustwood owns policy; wlroots owns backend, renderer, allocator, scene damage,
swapchains, synchronization and buffer lifecycle. The Wayland event loop handles
input, client requests, backend frames, signals, IPC and inotify. It blocks when
there is no work. No per-window raster copies, projection scene, animation timer,
periodic diagnostics, polling loop or widget renderer remains.

`server.c` establishes and tears down the backend and protocol lifetimes.
`output.c` configures monitors, publishes output-management state and commits a
scene only when `wlr_scene_output_needs_frame` says work is pending. Actual buffer
commits and backend callbacks have separate counters. wlroots decides whether a
buffer can be directly scanned out; Rustwood does not implement a competing path.
Fullscreen surfaces have no border nodes and can cover top-layer panels.

`view.c` owns xdg toplevel/popup listeners, focus and four plain border rectangles.
`workspace.c` owns output-relative placement and state transitions. Each view has
an owning output and a workspace index; one global workspace number selects the
visible windows on every output. The default is nine workspaces. Minimized and
inactive-workspace trees are disabled, so they cannot receive pointer focus.
Visible focus cycling includes minimized windows as explicit restoration targets.
Output layout positions are used only to position scene trees in the monitor
layout, not as an unbounded desktop coordinate system. Output removal drops its
references before migrating windows to a surviving enabled monitor.

The XWayland adapter uses wlroots' lazy server/XWM and converts X11's virtual-root
positions at its boundary. Override-redirect windows are displayed without normal
focus/placement policy. Managed X11 windows have separate listeners and share
workspaces, focus, interactive geometry and WM actions with native windows.
Its compatibility still requires real-client testing; see validation.md.

`layer.c` uses the wlroots layer scene helper, reserves exclusive zones and tracks
exclusive/on-demand keyboard focus. `protocols.c` exposes output management,
clipboard, capture, idle, cursor shape and session lock. Locking inserts an opaque
scene above all application/layer surfaces, cancels geometry grabs and removes
client focus. Lock acknowledgement waits for enabled outputs to present the
protected scene. A crashed locker leaves the opaque scene and input restriction
active; a replacement locker may recover it. Only explicit unlock restores normal
focus. These security-sensitive paths have a real-client regression test and are
not considered validated when that test is skipped.

`config.c` loads a bounded TOML candidate, validates schema and XKB, and publishes
nothing on error. `runtime.c` starts a reload worker only when needed; it parses
files and prepares the keymap outside the input loop. An eventfd transfers
completion. The event loop applies output state through wlroots backend test and
commit APIs, applies maps and rolls back maps on failure. Reload never reruns
autostart. Shutdown joins an outstanding worker and releases event sources before
destroying clients and backend objects.

IPC processes at most 16 datagrams per dispatch to avoid starving input. Launches
use posix_spawn with a child session, explicit signals and a filtered environment.
No compositor-level Lua interpreter was present in the original implementation;
none is introduced. System wlroots transitive dependencies may include Lua via
libwacom; Rustwood does not initialize it.

Allocation-free pointer movement updates scene positions and sends xdg geometry
requests. Configuration and output-management transactions allocate only on user
configuration changes. No blocking file reads occur on input or render paths.
There is no automatic tiling or compositor animation system.

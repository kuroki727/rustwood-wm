# Architecture

## Lifecycle and ownership

`main.c` parses CLI arguments and validates a candidate `struct config` before
allocating compositor resources. The configuration contains fixed-size owned
values; no TOML tree or temporary XKB objects survive a successful load.
The initial configuration is copied only after complete validation.

`struct server` is stack-owned by main. It owns the Wayland display, backend,
renderer, allocator, scene, output layout, seat, cursor, cursor manager, signal
sources and intrusive lists of outputs, views, keyboards and pointer devices. There is no global
server. wlroots owns protocol globals and protocol resource lifetimes. Logging
has one process-wide verbosity flag.

Initialization creates display/signals, backend, renderer and buffer protocols,
allocator, compositor/subcompositor/data-device globals, layout and scene,
xdg-shell, seat/cursor, and event subscriptions. A unique named socket is bound
before starting the backend. The internal `server_init` socket flag allows tests
to attach already-connected Wayland FDs without a listening socket; the CLI
always requests a named socket. There is no new user-facing mode or protocol.
Clients launched by bindings receive that socket
in their child environment; the server retains its parent environment so its
nested Wayland backend can keep using the existing session.

The event loop is `wl_display_run`. SIGINT/SIGTERM are Wayland event-loop sources
that terminate the display. SIGCHLD reaps spawned applications without blocking.
Backend loss terminates the loop; GPU loss also requests shutdown. No polling threads are used. Output frame callbacks advance camera motion using a shared monotonic clock.

Cleanup first marks shutdown, then disconnects clients (unmap/destroy listeners
remove views/popups), detaches all server-level subscriptions, destroys the backend (outputs/input devices remove their
wrappers), cursor resources, scene and layout, allocator, renderer, signal
sources and finally display/protocol globals. The same cleanup path handles
partial initialization. Callbacks avoid choosing a new focus during shutdown.
The wlroots 0.20 backend requires its new-input/new-output listener lists to be
empty when finished. `rw_unlisten` also handles partially initialized servers;
backend-destroy callbacks detach subscriptions on external backend loss.
Helper names are prefixed to avoid interposing the libc `listen` symbol.
Headless device/output cycles, rendering, partial initialization and UBSan have
been exercised. Real-client teardown and ASan/LSan still need validation outside
the restricted sandbox; no complete memory-safety claim is made.

## Events and scene graph

Backend events create output/input wrappers. Every wrapper unlinks its listeners
and list entry before freeing itself. Callbacks borrow wlroots objects only for
the duration of their documented lifetime.

The scene root contains the desktop background, layer-shell background/bottom,
windows, and layer-shell top/overlay subtrees in that stacking order. Each
output has a configured-color rectangle synchronized to its layout box. Each
view owns a wrapper tree containing a wlroots xdg surface subtree and four
non-overlapping border rectangles. The wrapper
stores a non-owning view pointer for hit testing, is disabled while unmapped,
and is explicitly destroyed with the view. xdg helper subtrees follow protocol
surface lifetimes. Popup helper trees are parented below their parent xdg tree;
small popup wrappers own commit/reposition/destroy subscriptions and observe
scene-node destruction. Either protocol destruction or parent scene destruction
clears the popup scene pointer and `xdg_surface.data`, preventing a stale reference.

Outputs select the preferred mode when available, initialize rendering, commit
an enabled state and join the layout. Scene outputs follow layout positions.
Frame events commit the scene then send frame completion timestamps. Output
request-state events apply nested resize requests. Layout changes update
backgrounds and the camera projection; world positions are preserved even when
windows no longer intersect an output. Destroying an output removes its wrapper and scene/layout associations.
Closing the last Wayland nested output terminates the compositor; ordinary
output removal is otherwise handled without changing parent desktop settings.

## Windows and focus

The xdg-shell global advertises v5, the minimum version for the already-defined
WM capabilities metadata. Initial configuration checks the actual toplevel
resource version before calling that setter. Clients bound at v1–v4 never take
that path. The compositor does not call the bounds, tiled, suspended or
constrained setters; raising the advertised version does not add those modes.

Views are created for xdg toplevel objects before their first surface commit.
Initial commits schedule an unconstrained floating size. Map centers the window
on the output under the cursor and activates it. Unmap cancels interactive
operations and restores focus to an eligible mapped window. Destroy removes
all event subscriptions, the scene wrapper and the view allocation.

`policy.c` is independent of wlroots: centering, resize clamping/edge anchoring
and mapped-window focus selection are shared with unit tests. Geometry uses
64-bit intermediate arithmetic and bounded integer coordinates to avoid overflow
on extreme client sizes or pointer deltas. Focus uses stable
creation order with wraparound and skips unmapped entries. A view's focus node
is embedded in the view, so there is no separately allocated registry or owner.
Focusing deactivates the previous toplevel, raises the new scene tree, activates
it and sends keyboard enter. Protocol popup grabs are delegated to wlroots.
Popups are unconstrained against the root toplevel's output on initial commit
and reposition; their initial configure is explicitly scheduled.

Interactive operations store only a borrowed mapped view, the initial pointer
position and window geometry, resize edges and initiating button. Motion either
moves the tree or requests a constrained xdg size. Client operations additionally
require a current seat pointer grab serial associated with the requesting view's
surface tree. Invalid or contradictory edges are rejected. Unmap/destroy clears
the borrowed grab pointer. Button release ends resize state and restores normal
hit testing. A compositor-consumed press also consumes its matching release,
even if the window disappears during the operation.

## Input

Each physical/nested keyboard gets a compiled XKB keymap and key/modifier/destroy
subscriptions. The seat's active keyboard follows the device delivering input.
Compositor shortcuts are matched against a compiled binding table; all other
key/modifier events are forwarded. Consumed key releases are tracked per device.
Keyboard enter filters consumed keys, so a focus change cannot hand a client a
shortcut key whose release the compositor will swallow. Shortcut consumption is
recorded before actions that may change focus.

Seat capabilities are derived from the live keyboard and pointer lists. A fresh
headless seat reports zero; keyboard-only input never implies a pointer. Each
pointer wrapper owns a device-destroy subscription; removing the final pointer
clears compositor grabs/consumed buttons and pointer focus before updating the
seat capabilities. Removing one of several devices preserves the capability.
Keyboard removal explicitly detaches the active device and selects a remaining
one only when necessary. Backend-owned devices remain owned by wlroots.

The cursor attaches to the layout and pointer devices. Relative/absolute motion
updates layout coordinates; scene hit testing finds both the leaf client surface
and owning toplevel. Seat notify functions deliver motion, buttons, axes and
frames through wlroots' grab mechanisms. Client cursor requests are accepted
only from the current pointer-focused seat client and outside compositor grabs.
Clipboard selection requests are delegated to the seat. Touch and data-device
start-drag integration are outside this phase.

## Extension boundaries

Configuration is a validated value snapshot. Safe reload can prepare a complete
candidate (including every replacement keymap) and publish it between event-loop
callbacks, retaining the old snapshot if any preparation fails. Input grabs need
an explicit policy when bindings change. Resource allocation must complete
before a config commit; no partial reload through callback-visible values.

Lua can invoke a narrow action interface on the event-loop thread with owned
handles rather than exporting raw wlroots pointers. IPC can use a user-owned
Unix socket in XDG_RUNTIME_DIR, bounded messages and event-loop FD sources.
Workspaces/layouts/rules can operate on view and policy metadata without taking
over rendering or input device ownership. Layer-shell v4 has separate scene layers and exclusive/on-demand keyboard
focus with restoration; wlroots scene helpers arrange anchors, margins and zones.
Floating windows do not yet respect panel usable areas. Titlebars and complete
popup placement/grab policy remain future work. XWayland requires a
separate view adapter, opt-in process lifecycle and explicit child environment.
Animations can schedule frames only while active.

Chroma and Island should remain optional clients of documented IPC/state APIs;
they should not become core dependencies. A GUI configuration editor and
environment profiles can use the same schema, candidate validation and atomic
apply/rollback path as live reload. None of these future integrations are
implemented in Phase 1.


## Standalone session

The same automatic backend serves nested, headless and hardware sessions. The
returned `wlr_session` is borrowed; wlroots and its event-loop lifetime own it.
Destroy listeners clear the borrowed pointer, and active listeners log seat
release/resume. DRM/libinput/libseat remain wlroots responsibilities, with no
second device manager. Physical sessions handle Ctrl+Alt+F1…F12 and skip commits
while inactive. A session without an enabled monitor fails startup.

`scripts/rustwood-session` sets an explicit DRM/libinput backend and isolated
D-Bus session. It preserves PAM/logind seat/VT metadata. Only hardware sessions
publish their created Wayland socket, and only the private bus receives activation
environment updates. Nested backend parent environment behavior is unchanged.
Install/removal owns a fixed set of paths with hashes, symlink refusal, preflight
checks and atomic file replacement. See `standalone-session.md` for operational
steps and unverified hardware behavior.

## Infinite canvas

See [Infinite Canvas MVP](infinite-canvas.md) for the coordinate contract, projection
ownership, input inverse transform, Overview, validation and safe candidate workflow.
The native xdg trees now belong to a separate world scene. The output scene contains
projected surface mirrors between bottom and top layer-shell trees. Only projected
boxes change with the camera; native client sizes and window world positions do not.

## Camera motion

`server.camera` is the displayed transform; `camera_target` is input intent.
`camera.c` handles grabs, sensitivity, scroll accumulation and zoom anchors.
`motion.c` integrates exponential following and optional friction analytically in
seconds, without a clock, allocation or event-loop dependency. `canvas.c` owns
coordinate conversion; hit testing always inverts the displayed camera.

Output callbacks advance the shared elapsed-time clock before projecting and
committing the scene. Mixed refresh rates do not add time twice and no output
waits for another output's callback. Input wakes outputs; animation schedules
successive output frames only while active. The existing wlroots scene damage
covers old/new projected boxes; buffers, grid and input use the same transform.
DRM seat suspension still skips output commits and resume requests fresh frames.
There is no camera timer or independent fixed-rate animation loop. If an
undamaged scene skips buffer submission, a per-output one-shot timer requests
the next frame after the output refresh period instead of an immediate idle
loop. Submitted buffers use the backend frame clock; receiving a frame cancels
the fallback timer. Idle motion never arms it.

See [Camera & Motion Polish](camera-motion.md) for parameters, validation,
limitations and the separate manual-test release candidate.

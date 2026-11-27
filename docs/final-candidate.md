# Final candidate: concrete shutdown fix

The second external run has **no SKIP tests**. Setup and compilation succeeded
in all four variants. Every FAIL is accounted for below; the repeated
INCOMPLETE/FAIL labels are not four independent build failures.

| Test | Debug | Release | ASan+LSan | UBSan |
| --- | --- | --- | --- | --- |
| xwayland-lifecycle | OK | OK | OK | OK |
| wlroots-renderer-probe | OK | OK | FAIL | OK |
| headless-renderer-fallback | OK | OK | FAIL | OK |
| headless-lifecycle | OK | OK | OK | OK |
| headless-paired | OK | OK | OK | OK |
| headless-paired-v1 | OK | OK | OK | OK |
| headless-paired-v2 | OK | OK | OK | OK |
| headless-paired-v4 | OK | OK | OK | OK |
| headless-paired-v5 | OK | OK | OK | OK |
| headless-paired-v6 | OK | OK | OK | OK |
| headless-paired-v7 | OK | OK | OK | OK |
| headless-no-input | OK | OK | OK | OK |
| headless-no-input-seat1 | OK | OK | OK | OK |
| headless-input-seat1 | OK | OK | OK | OK |
| headless-no-input-seat2 | OK | OK | OK | OK |
| headless-input-seat2 | OK | OK | OK | OK |
| headless-no-input-seat3 | OK | OK | OK | OK |
| headless-input-seat3 | OK | OK | OK | OK |
| headless-no-input-seat5 | OK | OK | OK | OK |
| headless-input-seat5 | OK | OK | OK | OK |
| test-infrastructure | OK | OK | OK | OK |
| upgrade-rollback | OK | OK | OK | OK |
| runtime-integration | FAIL | FAIL | FAIL | FAIL |
| session-integration | OK | OK | OK | OK |
| nested-launcher | OK | OK | OK | OK |
| headless-smoke | OK | OK | OK | OK |
| unit | OK | OK | OK | OK |

The separate Release nested run also failed only at clean shutdown. Its real
Wayland/X11 window actions, three X11 create/close cycles, workspaces, IPC/reload,
lock/unlock/crash/recovery and idle sampling completed first. Actual Intel HD 620
/ Mesa iris GLES2 was created; idle counters showed zero frames/buffer commits.
The surviving XID 2097157 is an unmapped associated override-redirect XWM object,
and the application's XID 4194304 disappeared after each cycle. The prior
socket-selection and baseline-assertion defects are confirmed resolved.

## Rustwood failure and fix

The ASan stack identifies `server_finish → wlr_xwayland_destroy → dissociate →
wlr_scene_node_destroy → wl_list_remove` with a write to address 0x8. A scene
subsurface helper is automatically destroyed with its wlr_surface, before the
XWayland dissociate callback. Rustwood retained its former tree pointer and tried
to destroy the already freed node. The same ownership pattern was unsafe for an
abruptly disconnected locker surface.

A small `scene_tree_ref` now observes the node destroy event, removes its listener
and clears the pointer. Role cleanup can safely run before or after helper/parent
cleanup. This fixes ownership rather than removing shutdown or weakening its
exit-code assertion. The Release shutdown must still return zero.

The production helper has a regression with 3000 child-helper-first,
parent-first and role-first destruction cycles, each followed by repeated finish.
The locker crash fixture now disconnects without sending protocol destructors,
so the server actually exercises abrupt surface/role destruction ordering.
The normal client proxy allocations are freed locally to retain LSan coverage.

## External library failures

Only the two isolated renderer creation probes report the known process-exit
Mesa EGL retention. The identical raw report from the minimal executable,
three iterations, reversed teardown and Mesa-only comparison establishes the
external allocation boundary. The scoped expected-report exception and exact
Build ID/roots/byte budget are documented in
[lsan-egl-exception.md](lsan-egl-exception.md). The complete LSan output remains
visible. A Rustwood scene crash, any new leak or a different Mesa build fails.

X0 already in use is normal parent-session coexistence; the new XWayland selected
:2. EGL enumeration warnings did not prevent iris GLES2 initialization. XWM
BadWindow/property warnings on closing X11 windows remain logged; no warning is
used to waive memory checks, XID cleanup or clean shutdown.

## Practical acceptance and installation

Use `scripts/accept-floating.py --install --publish` from the existing ordinary
Wayland terminal. This is a focused acceptance of the identified changes, not
another full four-configuration loop:

- Release: complete mandatory suite.
- ASan+LSan: complete mandatory suite, with only the two exact external exceptions.
- Debug and UBSan: changed scene-lifetime and real-client runtime paths.
- The same Release: real nested Wayland/X11/locker session and clean shutdown.

Physical DRM/scanout, physical 60/144 Hz/mixed-DPI modes, T480, suspend/VT and a
fresh SDDM login are explicitly unverified and are not acceptance blockers here.
They cannot be validated without hardware/session changes the user excluded.

Only after these required checks pass, the script prepares fresh backups and
migrated configuration, invokes the existing checked upgrade via sudo, checks
installed bytes, and publishes committed source to main without force. It records
receipt.json, installation.json (backup/rollback path) and publication.json.
Publication refuses a dirty source tree or a remote main that is not an ancestor.
On success it commits a factual docs/acceptance.md and updates README with actual
measurements, installed paths and remaining limits. No SDDM restart/settings or
Niri/Island/Chroma changes are performed.

The old system installation is retained until that acceptance completes. The
script needs an ordinary terminal because this agent's sandbox denies Unix bind,
SO_PEERCRED, GPU access and system-file writes. Sudo is requested only after the
verified Release and nested checks have passed, for the concrete backed-up
replacement. A failure does not authorize installation or publication.

Measured limits must remain honest: the preceding nested run sampled 256.83 MiB
RSS after the test workload, 0.0% CPU at three-second tick resolution and zero idle
frames. This exceeds the desired 50 MiB RSS target; the 17.6 MiB headless core
measurement does not establish hardware-session RSS. The new acceptance records
both empty startup and post-workload nested RSS; physical-session RSS/latency and
long-term stability remain unverified.

# Rustwood WM

A small floating-first Wayland compositor in C17 and wlroots 0.20.2–0.20.x.
Performance, predictable resource ownership and ordinary Unix applications take
precedence over decoration. Nine numbered workspaces share the monitor layout;
windows keep output-relative positions. No automatic tiling, panel, launcher UI,
widgets, shaders or compositor animations are included.

**Status:** floating Release candidate. The remaining external failure was a
confirmed scene ownership bug on XWayland shutdown; it has been fixed with a
helper/parent destruction regression. An exact external Mesa EGL retention
exception applies only to two isolated renderer probes; LSan stays enabled.
See [current acceptance and remaining limits](docs/final-candidate.md).
The previous installed session is retained until focused acceptance succeeds.

## Build and test

Requires a C17 compiler, Meson, Ninja, pkg-config, `wlroots-0.20` with XWayland
support, Wayland server/client and scanner, wayland-protocols, libxkbcommon,
POSIX threads and libm. Python 3.11+, desktop-file-utils and D-Bus tools support
testing and session scripts. tomlc99 and the layer-shell XML retain their licenses.
There are no dependency downloads. Runtime dependencies inherited from the
system wlroots build are visible with `ldd`; Rustwood does not embed Lua.

```sh
meson setup build-floating-debug --buildtype=debug
meson compile -C build-floating-debug
meson test -C build-floating-debug --print-errorlogs
meson setup build-floating-release --buildtype=release
meson compile -C build-floating-release
meson test -C build-floating-release --print-errorlogs
```

For policy/configuration tests without a compositor, configure a separate build
with `-Dcompositor=false`. To run the full matrix, including leak detection and
an automated nested test, from an ordinary Wayland terminal:

```sh
python3 scripts/validate-floating.py
```

The script records failures and skips and creates a source-fingerprinted receipt.
Only a complete run permits the prepared system upgrade. It never changes the
current session or installs files. Nested windows belong to the test process.

## Window controls

All bindings in [config/default.toml](config/default.toml) can be changed.

| Binding | Action |
| --- | --- |
| Super+Enter | Kitty |
| Super+D | Fuzzel |
| Super+Q | Request close |
| Super+F / Super+M / Super+H | Fullscreen / maximize / minimize |
| Super+1…9 | Switch workspace |
| Super+Shift+1…9 | Send focused window to workspace |
| Super+left mouse / right mouse | Move / resize |
| Super+arrows | Place on the corresponding half of the usable output |
| Alt+Tab | Cycle windows; minimized windows can be restored |
| Super+Shift+R | Reload configuration |
| Super+Shift+Q | End the Rustwood session |

Click focus is the default. Focus follows mouse is optional. Dragging near an
output edge snaps the window edge; it never starts automatic tiling. Layer-shell
exclusive zones reserve panel space; fullscreen covers the panel and disables
borders. Fullscreen and maximize preserve floating geometry. Output removal
moves windows to a surviving enabled output.

## Configuration and IPC

Configuration is TOML at `$XDG_CONFIG_HOME/rustwood-wm/config.toml`, defaulting to
`~/.config/rustwood-wm/config.toml`. `--config PATH` selects an explicit file.
`--check-config` validates without opening a display. The example documents
focus, borders, keyboard, monitors, workspaces, application rules and autostart.
A `[keybindings]` table replaces the complete binding table; omitting it uses
33 defaults. Modifiers match exactly apart from Caps/Num Lock; key symbols come
from XKB layout 0 so Latin bindings work with the Russian group selected.

The parser rejects unknown fields, wrong types, duplicate bindings and invalid
ranges. A worker prepares reload candidates and XKB maps; only the event loop
changes live state. Failed reloads retain the last valid configuration. Reload
uses an IPC action, SIGHUP, or directory inotify events, including atomic file
replacement. Autostart runs once, never on reload. If the config directory did
not exist at startup, create it and use SIGHUP or IPC for the first reload.

Terminal and launcher settings name executables; use wrappers for arguments.
Autostart is an explicit list of shell commands. Rules match shell globs against
Wayland app ID/title or XWayland WM_CLASS/title and are applied at map time.
Monitor refresh values use millihertz; output-management clients may configure
monitors externally. Animations are absent; `animations.enabled` must be false.

The private nonblocking datagram endpoint is `$XDG_RUNTIME_DIR/rustwood-PID-N.ipc`.
Spawned apps inherit its exact path as `RUSTWOOD_SOCKET`. From another terminal,
pass it explicitly; the client never guesses another session.

```sh
scripts/rustwoodctl --socket /run/user/1000/rustwood-PID-0.ipc status
scripts/rustwoodctl --socket /run/user/1000/rustwood-PID-0.ipc workspace_2
scripts/rustwoodctl --socket /run/user/1000/rustwood-PID-0.ipc reload
```

Other commands are the action names in the example, plus `restore`. Reload's
`ok` reply acknowledges queuing; `status` reports generation, pending status and
whether the latest reload succeeded. The log contains rejection details.
The endpoint is mode 0600 inside the user's mode 0700 runtime directory. Mutating
IPC and WM keybindings are disabled while locked. IPC is a same-user interface.

## Desktop integration

Layer-shell, clipboard/data-control, primary selection, output management,
foreign toplevel management, fractional scaling, viewporter, session lock,
idle notification/inhibition and screen capture use wlroots implementations.
Lazy XWayland starts its server only for an X11 connection. Native apps and all
external utilities remain separate processes. See
[protocols and remaining compatibility work](docs/protocol-compatibility.md).
PipeWire capture additionally requires an independently configured portal.

For a manual nested trial:

```sh
RUSTWOOD_BINARY="$PWD/build-floating-release/rustwood-wm" scripts/run-nested.sh
```

The parent compositor may intercept Super shortcuts. No parent configuration is
changed. Stop the printed child PID or press Ctrl+C in its launcher terminal.

## Install and roll back

For the repaired candidate on the current machine, focused acceptance can finish
the authorized upgrade and publication in one ordinary Wayland terminal:

```sh
python3 scripts/accept-floating.py --install --publish
```

It runs Release/ASan suites, changed Debug/UBSan lifecycle tests and the Release
nested session before asking sudo for installation. It saves rollback and checks
the remote branch before pushing. [Exact scope](docs/final-candidate.md).


For an existing installed Rustwood WM session, use the checked upgrade:

```sh
python3 scripts/upgrade-floating.py prepare
# Inspect the printed candidate directory and its plan.json/config.toml.
# After validate-floating.py has completed with no failures or skips:
sudo python3 scripts/upgrade-floating.py apply /absolute/printed/upgrade-directory
# Restore the exact saved files:
sudo /absolute/printed/upgrade-directory/rollback.sh
```

Preparation finds and checks the existing launcher/desktop paths, backs up the
binary, config, launcher, desktop and ownership manifest, migrates the old config,
checks ELF dependencies and stages exact bytes. Apply checks source/test receipts
and original hashes before replacement. It preserves the existing **Rustwood WM**
entry and changes no other session. Rollback verifies installed hashes before
restoring the backup. Neither operation restarts SDDM or ends a running session.
The current supported upgrade layout is `/usr/local/libexec/rustwood-wm`,
`/usr/local/bin/rustwood-session` and
`/usr/share/wayland-sessions/rustwood-wm.desktop`; unexpected paths are refused.

For a fresh installation after validation, the existing installer supports staging:

```sh
scripts/install-session.sh --binary "$PWD/build-floating-release/rustwood-wm" --destdir "$PWD/local/stage"
```

Omit `--destdir` and run via sudo for a system installation. The standalone
launcher uses DRM/libinput and a private D-Bus session. It requires the PAM runtime
directory and seat access and does not run the compositor as root.

[Architecture](docs/architecture.md) · [Validation and measurements](docs/validation.md) ·
[Manual hardware checklist](docs/manual-testing.md) · [Upgrade details](docs/installation.md)

# Rustwood WM

A floating-first Wayland compositor built around an infinite canvas.

## Overview

Rustwood WM is an independent compositor written in C17 using wlroots. Windows
occupy a continuous two-dimensional world; a camera selects the visible region.
The project currently targets wlroots 0.20.2–0.20.x and native Wayland clients.

## Philosophy

Floating windows are the default. Moving the viewport should preserve window
positions and application geometry. Configuration is explicit, resources have
clear ownership, and rendering follows output frames rather than a polling loop.
TOML is the current configuration format; scripting and IPC are future work.

## Infinite Canvas

Windows retain world coordinates, including negative positions. Panning moves
the camera, while zoom changes their screen projection without resizing client
buffers. Pointer input is transformed back into surface coordinates.

Overview fits mapped windows into the active output. Click a window to focus and
center it, or toggle Overview again to restore the previous camera. Outputs
share one camera and show adjacent regions of the same world. Fullscreen windows,
layer-shell surfaces and the cursor use screen coordinates.

## Features

- Floating xdg-shell windows and popups, focus, raising and window borders.
- Interactive move/resize with client size constraints, and fullscreen toggling.
- Infinite canvas, Overview, smooth camera motion and cursor-anchored zoom.
- Configurable keyboard/mouse bindings, XKB layouts and optional pointer focus.
- Layer-shell v4 surfaces, keyboard focus and basic popup support.
- Clipboard selection, output lifecycle handling and physical seat/VT integration.
- Separate nested launcher and a standalone DRM session launcher for SDDM.
- Configuration validation without starting a display or backend.

## Dependencies

Build requirements:

- C17 compiler, Meson, Ninja and pkg-config.
- `wlroots-0.20` pkg-config module, version >=0.20.2 and <0.21.
- Wayland server/client libraries, `wayland-scanner` and wayland-protocols.
- libxkbcommon and the system math library.
- Python 3.11+ for session scripts and tests (uses `tomllib`).
- `desktop-file-validate` and D-Bus tools for session integration and its tests.

The DRM backend requires wlroots built with DRM/libinput/session support and a
working seat provider. Kitty and Fuzzel are the default terminal and launcher;
other executable names can be configured. The tomlc99 parser and layer-shell
XML are vendored with their original licenses. Builds do not download dependencies.

## Build instructions

```sh
git clone https://github.com/kuroki727/rustwood-wm.git
cd rustwood-wm
meson setup build-debug --buildtype=debug
meson compile -C build-debug
meson test -C build-debug --print-errorlogs --num-processes 1
meson setup build-release --buildtype=release
meson compile -C build-release
meson test -C build-release --print-errorlogs --num-processes 1
./build-release/rustwood-wm --config config/default.toml --check-config
```

Project code builds with warnings as errors. For configuration, canvas and motion
unit tests without wlroots, use `meson setup build-policy -Dcompositor=false`,
then `meson test -C build-policy`. `scripts/validate.sh` runs the broader compiler
and sanitizer matrix; inspect failures and skips as well as its exit status.

For a nested trial from an existing Wayland session:

```sh
./scripts/run-nested.sh --config "$PWD/config/default.toml"
```

This forces the Wayland backend and prints a PID and log path. Parent compositor
shortcuts may intercept bindings. Exit with Super+Shift+Q or Ctrl+C in the launcher
terminal. See [manual testing](docs/manual-testing.md).

## Installation

Build and test first. To inspect an unprivileged staging installation:

```sh
./scripts/install-session.sh --destdir "$PWD/local/stage"
```

To install the standalone session on a machine where you intend to run Rustwood:

```sh
sudo ./scripts/install-session.sh
```

The installer copies the release binary to `/usr/local/libexec/rustwood-wm`,
the launcher to `/usr/local/bin/rustwood-session`, a desktop entry to
`/usr/share/wayland-sessions/rustwood-wm.desktop` and an ownership manifest to
`/usr/local/share/rustwood-wm/session-files.json`. It refuses foreign or modified
owned files. It does not install dependencies or create a user configuration.
`sudo ./scripts/uninstall-session.sh` removes matching owned files and retains
user configuration and logs. See the [session guide](docs/standalone-session.md).

## SDDM integration

After installation, select **Rustwood WM** in SDDM's Wayland session list. The
entry invokes the standalone launcher with DRM/libinput backends and a private
D-Bus session. A valid user login, runtime directory and seat access are required;
the compositor does not run as root. The launcher does not import its environment
into the shared systemd user manager. It rejects an inherited graphical display.

Super+Shift+Q exits the compositor. Session logs are stored beneath
`$XDG_STATE_HOME/rustwood-wm` (default `~/.local/state/rustwood-wm`). Keep access
to a TTY for recovery. The installation scripts register Rustwood's own session;
no SDDM configuration edits or changes to other compositor sessions are required.

## Keybindings

These are the bindings in [config/default.toml](config/default.toml).

| Binding | Action |
| --- | --- |
| Super+Return | Launch terminal |
| Super+D | Launch application launcher |
| Super+Q | Request window close |
| Super+Shift+Q | Exit compositor |
| Super+Button1 drag | Move window |
| Super+Button3 drag | Resize window |
| Super+F | Toggle fullscreen |
| Super+Tab | Toggle Overview |
| Alt+Button1 drag | Pan camera |
| Alt+ScrollUp / ScrollDown | Zoom in / out |
| Super+Left / Right / Up / Down | Step camera |
| Super+Home | Return camera origin to zero |
| Super+0 | Restore configured default zoom |

## Camera controls

Panning has adjustable sensitivity and exponential smoothing. Camera updates
follow output frame callbacks. Scroll zoom uses the magnitude of wheel/touchpad
input, accumulates multiplicative zoom and keeps the world point under the cursor
anchored throughout smoothing. Turning off `zoom_to_cursor` anchors zoom at the
center of the output under the cursor instead.

Pan and zoom have independent response times and smoothing switches. Optional
inertia decays after releasing a pan gesture; it is disabled by default.
`animations.enabled = false` or `animations.reduced_motion = true` disables both
smoothing and inertia. Overview can zoom below the normal minimum to include
distant windows. The [camera report](docs/camera-motion.md) documents the model,
legacy configuration compatibility and earlier validation limits.

## TOML configuration

The default location is `$XDG_CONFIG_HOME/rustwood-wm/config.toml`, falling back
to `~/.config/rustwood-wm/config.toml`. A missing default file uses built-in
defaults. An explicitly requested missing file is an error.

```sh
mkdir -p ~/.config/rustwood-wm
cp config/default.toml ~/.config/rustwood-wm/config.toml
./build-release/rustwood-wm --config ~/.config/rustwood-wm/config.toml --check-config
```

Camera settings from the complete example:

```toml
[camera]
pan_sensitivity = 0.65
pan_smoothing = true
pan_response_ms = 35.0
zoom_sensitivity = 0.08
zoom_smoothing = true
zoom_response_ms = 120.0
zoom_to_cursor = true
min_zoom = 0.20
max_zoom = 3.00
default_zoom = 1.00
inertia = false
inertia_friction = 8.0
pan_step = 200.0
overview_padding = 40.0
diagnostics = false

[animations]
enabled = true
reduced_motion = false
```

Other tables configure terminal/launcher executable names, focus policy,
background color, centered placement, XKB layout/options and bindings. Commands
are executed directly without shell expansion or arguments; use an executable
wrapper when arguments are needed. A custom `[keybindings]` table replaces the
entire default table, with up to 32 entries. Modifiers match exactly, ignoring
Caps Lock and Num Lock; keyboard shortcuts resolve in XKB layout 0.

Unknown keys, invalid values/types and duplicate equivalent bindings reject the
configuration. There is no live reload: restart Rustwood after editing TOML.

## Roadmap

- Broader hardware, mixed refresh/DPI and application compatibility testing.
- Canvas projection profiling with many surfaces and improved resize tracking.
- Window rules, decorations and output policy.
- Transactional configuration reload and a local IPC API.
- Lua scripting, workspaces and optional tiling policies.
- Optional XWayland and desktop/portal integration.

These items are planned, not implemented. See [roadmap](docs/roadmap.md).

## Project status

Early public development snapshot. The user successfully tested the installed
`camera-motion-1` release candidate in a real DRM session through SDDM and
visually confirmed smooth panning and zooming. This is manual acceptance on one
setup, not a hardware compatibility matrix or a measured frame-pacing result.
The initial publication keeps the tested compositor source unchanged.

Automated results and candidate provenance are recorded in the
[publication validation report](docs/publication-validation.md). Earlier camera
runs had 17 Wayland socket/credential skips and one D-Bus integration failure per
build in the restricted environment. Earlier LSan runs failed under ptrace;
ASan reruns disabled leak detection. Those checks are not claimed as passed.
Historical reports describe their own snapshots, not current release coverage.

No XWayland, maximization, workspaces, tiling, titlebars, drag-and-drop integration,
IPC, Lua, live reload or complete portal integration is provided. Hardware hotplug,
VT/resume, mixed refresh/DPI, popup grabs and broad client compatibility require
further coverage. Fractional zoom can quantize projected edges to integer scene
boxes. Large scenes need profiling; GPU loss exits rather than recovering.
There is no claim of production readiness or verified absence of leaks.

## License

Rustwood WM is distributed under the existing [MIT License](LICENSE).
Vendored tomlc99 is MIT licensed, with notices in
[third_party/tomlc99](third_party/tomlc99/LICENSE). The layer-shell protocol XML
retains its original permissive notice in
[protocols/wlr-layer-shell-unstable-v1.xml](protocols/wlr-layer-shell-unstable-v1.xml).
System dependencies retain their respective licenses; no new project license
has been selected for this publication.

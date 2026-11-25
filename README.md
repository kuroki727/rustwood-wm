# Rustwood WM

Rustwood is an independent, floating-first Wayland compositor written in C17
with wlroots. Phase 1 establishes a small compositor foundation for a future
configurable desktop. It is not a fork of another window manager.

**Development status:** the full compositor builds with GCC Debug/Release and
Clang against installed wlroots 0.20.2. Headless initialization, pixel rendering,
output/input lifecycle, signal shutdown, spawning and launcher tests pass,
including UBSan. Real-client tests are blocked here by sandbox restrictions on
Unix `bind()` and `SO_PEERCRED`; ASan/LSan runs fail in LeakSanitizer with its
ptrace diagnostic. No interactive nested testing has been performed. This is
not a complete MVP signoff. External testing of commit 022d069 confirmed the
xdg-shell compatibility cases; the remaining no-input seat failure is addressed
in this follow-up. See [seat capabilities validation](docs/seat-capabilities.md),
[protocol validation](docs/protocol-compatibility.md) and the
[earlier foundation record](docs/validation.md).

The design favors explicit resource ownership, small modules, event-driven
operation, validated configuration and a limited dependency set. Future Lua,
IPC and desktop integrations are deliberately outside this phase.

## Dependencies and build

Target API: **wlroots 0.20.2 through 0.20.x**, exposed as `wlroots-0.20` in
pkg-config. Wayland server/client and scanner, wayland-protocols, xkbcommon,
a C17 compiler, Meson, Ninja, pkg-config and Python 3 (launcher/tests) are needed.
Kitty is the default terminal. The MIT-licensed tomlc99 parser is vendored with
its license and Git blob hashes in `third_party/tomlc99/README.rustwood`.
No Meson dependency downloads or global installation are performed.

On Arch, install missing dependencies yourself if needed:

```sh
sudo pacman -S --needed wlroots0.20 wayland-protocols
```

For a fresh Arch development system, the complete package list is:

```sh
sudo pacman -S --needed base-devel meson ninja pkgconf wlroots0.20 wayland wayland-protocols libxkbcommon python kitty
```

```sh
cd ~/Projects/rustwood-wm
meson setup build-debug --buildtype=debug
meson compile -C build-debug
meson test -C build-debug --print-errorlogs
meson setup build-release --buildtype=release
meson compile -C build-release
```

Warnings are errors in project code. `scripts/validate.sh` builds GCC debug,
GCC release, Clang when available, ASan, UBSan and standalone LeakSanitizer
variants and runs their tests. It collects all build/test results, saves logs in
`local/validation/run-*` and returns nonzero if any suite fails. Environment
restrictions appear as explicit skips or sanitizer failures, never silent passes.
It launches only the headless backend and launcher mocks, never a nested GUI or
DRM session. `headless-lifecycle` shares the actual compositor object files;
`headless-paired` uses a real xdg client over preconnected socketpairs, with a
separate test control FD that is never exposed by the production compositor.
Run the complete suite from your own terminal outside the restricted command
sandbox before the first GUI trial. The client version matrix binds v1–v5 and
also requests v6/v7 (negotiating down to the advertised v5). The unsuffixed
`headless-paired` test keeps the original v3 client; the other cases have version
suffixes. `headless-no-input*` checks a seat with zero input capabilities;
`headless-input-seat*` checks device hotplug and version-aware resource release
at seat versions 1, 2, 3 and 5 (the main paired tests use seat v7). Native socket
smoke also uses no devices. Interactive cases retain move/resize/focus and assert
actual pointer and keyboard events. Client failures and log paths are printed
by `validate.sh`.
For policy/configuration tests without wlroots:

```sh
meson setup build-policy -Dcompositor=false --buildtype=debug
meson test -C build-policy --print-errorlogs
```

## Safe nested launch

From your existing Wayland session, after a successful build:

```sh
./build-debug/rustwood-wm --config config/default.toml --check-config
./scripts/run-nested.sh --debug
```

The launcher forces `WLR_BACKENDS=wayland` and one nested output. It runs in the
foreground and prints the compositor PID and a private log directory under
`local/nested/session-*`. Follow the log in a second terminal with
`tail -f /the/printed/path/compositor.log`. Override the binary using
`RUSTWOOD_BINARY="$PWD/build-address/rustwood-wm" ./scripts/run-nested.sh`.

Each compositor creates a socket named `rustwood-PID-N` in your runtime
directory. The Wayland backend uses the inherited parent display; applications
spawned inside Rustwood receive the Rustwood display instead. `DISPLAY`,
`WAYLAND_SOCKET` and known parent-compositor IPC variables are removed from
spawned applications. No environment is imported into systemd or D-Bus.
This is display/environment isolation, not a security sandbox or a separate
D-Bus session. Files and application settings remain shared with your user.

Stop using **Super+Shift+Q inside Rustwood**, **Ctrl+C in the launcher terminal**,
or `kill -TERM PID` with the exact printed compositor PID. Closing the last
nested output also requests shutdown. The launcher never signals Niri, other
compositors, or arbitrary process groups. Client connections close during
shutdown. No session files, autostart, services, Island or Chroma are modified.
Do not use a bare compositor invocation to test on your working desktop:
the wlroots automatic backend can select DRM outside an existing Wayland session.

Parent compositor shortcuts can intercept Super combinations before Rustwood
receives them. For manual testing, pass a project-local config with alternative
bindings (for example Alt+Return); do not change Niri's configuration.

## Configuration and CLI

```text
rustwood-wm --help
rustwood-wm --version
rustwood-wm --config PATH
rustwood-wm --check-config
rustwood-wm --debug
```

The default path is `$XDG_CONFIG_HOME/rustwood-wm/config.toml`, falling back to
`~/.config/rustwood-wm/config.toml`. A missing default file selects built-in
defaults; an explicitly requested missing file is an error. `--check-config`
parses and validates without creating a display or backend. Errors exit nonzero.
Logs have ERROR, WARN, INFO and DEBUG levels; `--debug` enables DEBUG including
wlroots messages.

[config/default.toml](config/default.toml) is the working schema:

- `general.terminal`: executable name or path, passed directly to `exec`, with
  no shell expansion or command-line arguments. Use your own executable wrapper
  if arguments are needed.
- `general.focus_follows_mouse`: focus on pointer motion when true; click focus
  and keyboard cycling otherwise.
- `appearance.background`: exactly `#RRGGBB`.
- `window.placement`: `center`, the sole supported placement policy.
- `input.keyboard.layout` / `options`: XKB layout and options, compiled before
  backend initialization and applied to each keyboard. Defaults: `us,ru` and
  `grp:alt_shift_toggle`. An empty options string is allowed.
- `keybindings`: a table replacing the default binding table in its entirety.
  An empty table removes all compositor bindings. Up to 32 entries are allowed.
  Modifiers: `Super`, `Shift`, `Ctrl`, `Alt`; keys use XKB keysym names.
  `Button1` and `Button3` accept only move/resize actions. Modifier matching is
  exact, ignoring Caps Lock and Num Lock. Keyboard shortcuts resolve in XKB
  layout 0, so the default Latin shortcuts remain available in the Russian group.

Unknown keys, wrong types, duplicate equivalent bindings, malformed TOML and
invalid values fail without partially applying configuration. Omitted settings
use defaults. Configuration is loaded into a candidate value before publishing;
there is no live reload in this version.

| Default binding | Action |
| --- | --- |
| Super+Return | `spawn_terminal` |
| Super+Q | `close_window` (xdg close request) |
| Super+Tab | `cycle_focus` |
| Super+Shift+Q | `exit` |
| Super+Button1 | `move_window` |
| Super+Button3 | `resize_window` (bottom/right edges) |

## Scope and limitations

The sources implement floating xdg toplevels and popups, scene-based rendering,
click/optional pointer focus, activation and raising, initial centering,
interactive move/resize, client serial validation, minimum/maximum resize limits,
keyboard/pointer forwarding, clipboard selection, output lifecycle, signals and
explicit shutdown. Client-facing window behavior still requires successful real-client and GUI
validation; see the status above.

There are no workspaces, tiling, fullscreen/maximize modes, decorations,
layer-shell, XWayland, touch gestures, drag-and-drop integration, IPC, Lua,
animations, live reload or desktop integration. Unsupported maximize/fullscreen
requests receive a configure retaining floating state. GPU loss exits cleanly
rather than attempting renderer recovery. Resize configures are asynchronous;
strict opposite-edge anchoring for slow/nonconforming clients is not guaranteed.
Output hotplug, scaling, valid client-initiated grabs, focus during popup grabs
and application compatibility need manual coverage. There is no claim yet of
production readiness or proven absence of all leaks.

See [architecture](docs/architecture.md), [roadmap](docs/roadmap.md), and
[manual test checklist](docs/manual-testing.md).

# Manual nested verification

The compositor builds successfully and the external Debug headless suite has
passed 20/20; see [the validation record](external-debug-validation.md).
Interactive nested GUI verification is still pending. Before opening it, run `./scripts/validate.sh` from your own terminal, outside the restricted command
sandbox, and inspect every failed/skipped result. This checklist has
**not** been performed in the current environment. Keep a terminal open in Niri.
Do not install a session file or change Niri, services, autostart, application
configuration, Island or Chroma.

Full compiler/sanitizer validation (headless only):

```sh
cd ~/Projects/rustwood-wm
./scripts/validate.sh
```

Reproduce the confirmed Debug suite:

```sh
meson test -C build-debug --print-errorlogs --num-processes 1
```

First manual nested launch from your existing Niri terminal:

```sh
cd ~/Projects/rustwood-wm
./build-debug/rustwood-wm --config "$PWD/config/default.toml" --check-config
./scripts/run-nested.sh --debug
```

Record the printed PID and log path. Follow that exact log from a second Niri
terminal. Stop at any time with Ctrl+C in the launcher terminal, or
`kill -TERM PRINTED_PID`. Do not signal processes by name.

| Check | Expected result |
| --- | --- |
| Nested output opens | Solid #181614 background, usable cursor, no parent output changes |
| Super+Return in Rustwood | Kitty appears inside the nested output |
| `printf '%s\n' "$WAYLAND_DISPLAY"` in that Kitty | `rustwood-PID-N`, distinct from the Niri terminal value |
| Type Latin/Russian; Alt+Shift | XKB us/ru group switch, typed events reach the client |
| Open a second Kitty | New floating window centered and active, first deactivated |
| Super+Tab repeatedly | Focus cycles through mapped windows and wraps |
| Click an obscured window | Keyboard focus and stacking follow the clicked view |
| Super+Button1 drag/release | Window moves; release returns to normal pointer forwarding |
| Super+Button3 drag/release | Bottom/right resize; client min/max sizes respected |
| Client CSD move/resize | Valid serial starts operation; ends on initiating release |
| Open a client menu/submenu | Popup maps, follows its parent, receives input, dismisses correctly |
| Super+Q | Active client receives xdg close; another mapped window gains focus |
| Client exits during a drag | No crash or stale grab; matching release does not reach another client |
| Close/reopen windows many times | No crash, stale scene nodes or focus loss |
| Resize nested output | Layout and background track the new size |
| Super+Shift+Q | Only Rustwood stops; launcher returns; socket and lock disappear |
| Restart, then Ctrl+C in launcher | Graceful termination with logs retained |
| Restart, then close nested host window | Last output closes the compositor; Niri stays running |

If Niri captures a shortcut, use a temporary config **inside this repository**:

```sh
mkdir -p local
cp config/default.toml local/manual.toml
# Edit only local/manual.toml to choose bindings unused by the parent compositor.
./scripts/run-nested.sh --config "$PWD/local/manual.toml" --debug
```

Also test a local config with `focus_follows_mouse = true`, `layout = "us"`,
`options = ""`, a visibly different background, an alternate terminal executable,
and alternate hotkeys. Restart between changes; there is no live reload.
No application configuration needs to be edited.

For a sanitizer build, use the corresponding local binary via `RUSTWOOD_BINARY`.
Run the headless tests first. A clean policy sanitizer run alone is not evidence
that wlroots objects or GUI paths are free of leaks. Record GPU renderer,
versions, logs, failed cases and any parent-shortcut interference before deciding
whether Phase 1 is ready for release.

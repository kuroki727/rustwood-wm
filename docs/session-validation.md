# Standalone session implementation validation — 2026-11-25

> Historical implementation-stage record. For initial public snapshot results and
> subsequent user DRM/SDDM acceptance, see [publication validation](publication-validation.md).

Base commit: `90968e1`. These results describe the working-tree implementation,
not the older 20-test baseline in `external-debug-validation.md`.

## Results

| Check | Result |
| --- | --- |
| GCC 16.2.1 Debug compile, C17/warnings as errors | PASS |
| GCC 16.2.1 Release compile | PASS |
| Complete Debug Meson suite, outside socket sandbox | 21 PASS, 0 FAIL, 0 SKIP |
| Complete Release Meson suite, outside socket sandbox | 21 PASS, 0 FAIL, 0 SKIP |
| desktop-file-validate | PASS (also required by staged install tests) |
| System install/uninstall | NOT PERFORMED |
| Real SDDM login/logout | NOT PERFORMED |
| DRM/KMS, physical libinput, VT switch/resume | NOT PERFORMED |
| Real Kitty/Fuzzel interactive use | NOT PERFORMED |
| Interactive nested GUI | NOT PERFORMED |

Commands:

```sh
meson compile -C build-debug
meson compile -C build-release
meson test -C build-debug --print-errorlogs --num-processes 1
meson test -C build-release --print-errorlogs --num-processes 1
```

Meson logs are under each build directory's `meson-logs/testlog.txt` and
`testlog.json`. The full tests were explicitly allowed outside the restricted
sandbox, which otherwise forbids Wayland Unix socket bind/SO_PEERCRED and D-Bus
socket creation. No test starts DRM; the launcher's real exec test substitutes
a tiny failing mock process, with no production binary override mechanism.

## Coverage

The original 20 test entries remain, with one new `session-integration` entry.
Real-client suites additionally create layer-shell overlay surfaces repeatedly,
verify configure dimensions, mapping, exclusive keyboard focus, topmost hit
testing, unmap/remap and focus restoration/destruction. They run across the
existing xdg-shell/seat version matrix, both with synthetic input and with no
input. Scene assertions verify active/inactive border colors and width.
Existing tests retain multiple windows, move/resize limits, popup hit testing,
keyboard/pointer/axis forwarding, focus, device hotplug, output lifecycle,
spawn isolation, socket cleanup and SIGINT/SIGTERM termination.

`session-integration` checks staging file contents/modes and absolute Exec/TryExec,
desktop validation, repeated install/removal, refusal of foreign/modified files
and symlinks, missing binary, retention of a Niri sentinel, launcher display/runtime
and executable guards, backend/XDG/environment sanitation and argument forwarding.
It also starts a real private D-Bus wrapper around a mock child returning 23 and
checks preservation of that error status plus diagnostic logging. The root guard
is replaced only in the in-process unit test; production launcher has no bypass.
Unit tests check the launcher TOML option and binding action, including wrong type.

The first outside-sandbox protocol run exposed a real layer-shell remap error:
configure from an unmap callback was sent before wlroots cleared the old serials.
Arrangement now occurs after the reset, and the repeated real-client scenarios
pass. This was a new implementation defect, not an environment skip.

The results confirm software regressions in simulated outputs/input. They do
not establish DRM modeset success, hardware cursor, seat permissions, VT recovery,
real application compatibility or return to SDDM. Manual acceptance and TTY
rollback are in `standalone-session.md`.

## Changed and added files

- `README.md`
- `config/default.toml`
- `docs/architecture.md`
- `docs/session-validation.md`
- `docs/standalone-session.md`
- `include/config.h`
- `include/server.h`
- `meson.build`
- `protocols/README.md`
- `protocols/wlr-layer-shell-unstable-v1.xml`
- `scripts/install-session.sh`
- `scripts/rustwood-session`
- `scripts/session_files.py`
- `scripts/uninstall-session.sh`
- `session/rustwood-wm.desktop`
- `src/config/config.c`
- `src/core/server.c`
- `src/input/keyboard.c`
- `src/input/pointer.c`
- `src/output/output.c`
- `src/window/layer.c`
- `src/window/view.c`
- `tests/client.c`
- `tests/headless.c`
- `tests/session.py`
- `tests/unit.c`

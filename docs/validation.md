# Validation record — 2026-11-25

This is a partial implementation/validation record, **not a completed MVP signoff**.
The complete compositor could not be compiled because the host has no wlroots
package, library or headers. No compositor process has been launched, even
headless. GUI behavior and full resource lifetime correctness remain unverified.

## Environment

- Arch Linux on the existing T470 development environment; parent session Niri.
- GCC 16.2.1; Clang 23.1.5; Meson 1.12.1; Ninja 1.13.2.
- wayland-server/client and scanner 1.26.0; xkbcommon 1.13.2; pkg-config 3.0.10.
- Kitty 0.50.0-1 installed.
- wlroots: **not installed**. Arch package database advertises
  `wlroots0.20 0.20.2-1`; Meson targets its `wlroots-0.20` API.
- wayland-protocols: **not installed**. A cached 1.49-1 package was extracted
  only into the ignored project-local `local/protocols` directory to compile
  the standalone smoke client. System package database advertises 1.50-1.
- TOML: unmodified vendored tomlc99, MIT. Exact Git blob identifiers are in
  `third_party/tomlc99/README.rustwood`.

Network downloads from the command environment fail DNS resolution. No sudo,
package installation, environment/session registration or global installation
was attempted. The user was given the missing-package command:

```sh
sudo pacman -S --needed wlroots0.20 wayland-protocols
```

The implementation was checked against the upstream API documentation at
https://wlroots.pages.freedesktop.org/wlroots/ while drafting. This is not a
substitute for verifying the actual installed 0.20.2 headers and linking/running.

## Builds and tests actually performed

| Check | Scope | Result |
| --- | --- | --- |
| GCC Debug | config, geometry, focus policy, vendored TOML, unit runner | PASS, strict warnings |
| GCC Release | same modules | PASS, strict warnings |
| Clang Debug | same modules | PASS, strict warnings |
| UBSan | same modules | PASS, no reported UB |
| ASan + UBSan | same modules | Built; test FAIL/SIGABRT in LeakSanitizer initialization/finalization |
| Unit tests | latest source, each successful build above | 605 checks pass |
| Smoke client GCC | actual Wayland client, generated xdg protocol | Compiles with -Wall -Wextra -Wpedantic -Werror |
| Smoke client Clang | same | Compiles with the same strict warnings |
| Shell launcher/validation scripts | sh -n | PASS |
| Python launcher/smoke scripts | py_compile | PASS |
| Launcher mock | own non-GUI mock child | PASS: forced Wayland, parent display retained, inherited socket FD unset, PID/log files, SIGTERM forwarding |
| Complete compositor GCC Debug | Meson setup | BLOCKED: dependency wlroots-0.20 not found |
| Complete compositor Release/Clang/sanitizers | all depend on missing headers/library | BLOCKED; not executed |
| Headless integration | prepared Python harness + real xdg/shm client | NOT RUN: compositor unavailable |
| Nested GUI/manual input | manual-only checklist | NOT RUN |

The failing sanitizer log says:

```text
LeakSanitizer has encountered a fatal error.
HINT: LeakSanitizer does not work under ptrace (strace, gdb, etc)
```

This is a failed/incomplete sanitizer run. Leak detection was not disabled and
it must be repeated in an environment where LeakSanitizer can inspect processes.
No blanket memory-safety or leak-free claim is made. Logs remain in
`build-policy*/meson-logs/testlog.txt`; full setup failure is recorded in
`build-debug/meson-logs/meson-log.txt`.

Unit coverage includes absent optional/explicit files, broken TOML, scalar/table
type substitutions, invalid booleans/colors/placement/bindings, unknown keys,
case-equivalent bindings, malformed modifier strings, transactional preservation
of the old config on error, actual configured values, 100 load/free cycles,
centering with negative output coordinates and oversized windows, min/max resize
constraints, edge anchoring, focus wraparound, unmapped-window skipping and
removing the active focus candidate.

Issues found and corrected during testing/review: a null-table lookup when
`[input]` was absent, permissive hexadecimal scanning, malformed binding prefix/
suffix acceptance, a delimiter ambiguity in schema-key validation, an all-unmapped
focus loop, and unmatched releases from compositor pointer bindings. These fixes
are not evidence that unexecuted compositor paths are correct.

## Prepared integration coverage, still pending

`tests/smoke.py` restricts the compositor to headless/pixman with a fresh private
runtime directory. It checks CLI/config failures, invalid backend selection,
inaccessible socket runtime path, repeated SIGINT/SIGTERM shutdown and socket
cleanup. `tests/client.c` creates real shared-memory xdg windows and popups,
waits for frame callbacks, checks activation transfer/restoration when the active
window is destroyed, submits invalid interactive serials and repeats unmap/remap
and create/destroy cycles. Meson registers this as `headless-smoke` only when the
complete compositor is enabled. This suite has not yet been executed.

Valid interactive move/resize, real keyboard/mouse focus, terminal display
isolation, popup input/grabs, output hotplug/scaling and client size negotiation
require the [manual checklist](manual-testing.md). ASan must cover full lifecycle
and client tests before accepting resource ownership as verified.

## Resume the validation gate

After the dependency installation, first check the installed versions and finish
API/compiler fixes rather than interpreting the sources as already validated:

```sh
cd ~/Projects/rustwood-wm
pkg-config --modversion wlroots-0.20 wayland-protocols
./scripts/validate.sh
```

That script does not open GUI windows. Only after the full build and non-GUI
checks succeed, manually run:

```sh
./build-debug/rustwood-wm --config config/default.toml --check-config
./scripts/run-nested.sh --debug
```

No parent-session settings or third-party repositories were changed. The Git
branch is `develop/compositor-foundation`. Nothing was pushed, published,
tagged or released.

# Initial public snapshot validation — 2026-11-26

## Candidate provenance and manual acceptance

The user reports successful testing of the installed `camera-motion-1` candidate
in a real DRM session entered through SDDM, with visually smooth camera panning
and zooming. This is the user's manual acceptance, not an automated measurement.
No broader hardware matrix, mixed refresh/DPI, VT/resume, exhaustive application
coverage or leak-free result is inferred from that report.

Before publication preparation, all 66 regular files in the local candidate source
archive matched the working tree. All 19 stage-file hashes in the candidate
manifest matched. The installed binary, frozen candidate, existing Release build
and fresh publication Release build have the same SHA-256:

```text
2e706978b9c486c0b47345e531da213436339193921edd7dc33a713017227c76
```

Publication preparation changes documentation and ignore rules only. Compositor
sources, build definitions, scripts, tests and example configuration are preserved
from the tested candidate. The binary still reports `0.0.1 camera-motion-1`;
this publication creates neither a version tag nor a GitHub Release.
No installed compositor, working configuration, Niri or SDDM files were changed.

## Fresh automated checks

Environment: GCC 16.2.1, Meson 1.12.1, wlroots 0.20.2, Wayland 1.26.0,
wayland-protocols 1.50 and libxkbcommon 1.13.2 on x86_64.

| Check | Result |
| --- | --- |
| Fresh Debug setup and compilation, warnings as errors | PASS |
| Fresh Release setup and compilation, warnings as errors | PASS |
| Complete Debug Meson suite through approved test command | 25 PASS, 0 FAIL, 0 SKIP |
| Complete Release Meson suite through approved test command | 25 PASS, 0 FAIL, 0 SKIP |
| Explicit example TOML validation, both fresh binaries | PASS |
| `desktop-file-validate session/rustwood-wm.desktop` | PASS |
| Fresh Release hash compared with installed candidate | MATCH |
| New DRM/GUI launch by the publication agent | NOT PERFORMED |
| New sanitizer/leak matrix for publication | NOT PERFORMED |

Commands, from the repository root:

```sh
meson setup build-public-debug --buildtype=debug
meson compile -C build-public-debug
meson test -C build-public-debug --print-errorlogs --num-processes 1
meson setup build-public-release --buildtype=release
meson compile -C build-public-release
meson test -C build-public-release --print-errorlogs --num-processes 1
./build-public-debug/rustwood-wm --config config/default.toml --check-config
./build-public-release/rustwood-wm --config config/default.toml --check-config
desktop-file-validate session/rustwood-wm.desktop
```

The complete suites include real Wayland test clients, xdg/seat version scenarios,
renderer fallback, lifecycle, session staging with a mock compositor and private
D-Bus wrapper, canvas update, nested launcher, configuration/policy and camera
motion. The test harness uses synthetic input and headless outputs. Session tests
do not start DRM and do not install system files.

Raw local Meson journals remain under `build-public-{debug,release}/meson-logs/`.
They are excluded from Git because they contain host paths and runtime details.

## Restricted and historical runs

The first fresh runs through a restricted Python command wrapper produced, for
each build, 7 PASS, 17 SKIP and 1 FAIL. Wayland client tests skipped because of
socket/credential restrictions; `session-integration` failed when the private
D-Bus wrapper could not bind a socket. A separate restricted
`dbus-run-session -- /bin/true` returned 127 and reported `Operation not permitted`.
The complete suites were then rerun through the existing approved `meson test`
command, producing the 25/25 results above. The restricted runs are not passes.

The earlier [camera-stage report](camera-motion.md) records the same restricted
7/17/1 outcome for Debug, Release, Clang, UBSan and ASan without leak detection.
Earlier LeakSanitizer and ASan leak checks failed under ptrace; ASan was rerun
with `detect_leaks=0`. Those runs do not establish absence of leaks. The older
20-test foundation and 21-test session results describe earlier source snapshots.
No historical failures or skips have been relabeled as successes.

## Publication audit and history

The five original development commits and both original local branches were
inspected. Both branches initially pointed at `90968e1`; Canvas/session/motion
work existed as uncommitted tracked and untracked files. This work is retained
in a new commit on `camera-motion-polish`, then integrated into `main` without
rewriting the five original commits. `develop/compositor-foundation` remains a
local historical branch. The initial remote was empty; no divergent history
needed reconciliation.

Every unique reachable historical blob and the publication index were checked
for private keys, common service tokens, credential assignments, credential URLs,
private host paths and binary artifacts, with source/documentation review.
No secrets or private configuration were found in the publishable history.
Existing author identity metadata is retained as part of development history.
Local absolute paths in new documentation were replaced with portable examples.
This review is not a guarantee that every possible secret format can be detected.

The existing MIT project license is unchanged. Vendored tomlc99 retains CK Tan's
MIT license and source notices; its recorded upstream Git blob hashes match the
vendored files. The layer-shell XML retains Drew DeVault's complete permissive
copyright/permission notice. Local package metadata lists MIT for wlroots,
Wayland, libxkbcommon and wayland-protocols; those are system dependencies, not
vendored binaries. No new licensing choice was made.

## Exclusions

- All `build*/` trees: binaries, object/static libraries, generated protocol code,
  compile databases, Meson/Ninja state and raw test logs.
- All `local/`: candidate binaries/source archives, manifests, stage patches,
  before/after backups, rollback bundles, diagnostics and nested/session logs.
- Python/editor caches, compiler output, core dumps, logs and temporary/backups.
- `.env` files and explicitly local/personal/private TOML files under `config/`.

These files remain on disk. The public tree retains the default TOML, vendored
sources/licenses, protocol XML, all tests, build definitions, session entries,
installation/update/audit scripts and development documentation.

## Remaining technical work

Leak detection outside ptrace; broader hardware and client validation; mixed
refresh/DPI and VT/resume coverage; profiling projection/mirror lookup for large
scenes; fractional-scale edge quantization; slow-client resize tracking and
popup-grab focus. The camera is shared across outputs. GPU loss exits instead of
recovering. XWayland, IPC, Lua, workspaces, tiling, live reload and complete portal
integration remain unimplemented.

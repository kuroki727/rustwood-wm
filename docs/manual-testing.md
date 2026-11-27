# Checks still required on hardware

Run automated checks first with `python3 scripts/validate-floating.py` from a
normal Wayland terminal. It opens only owned nested outputs, exercises IPC,
reload, window state and lock behavior, then exits them. A failed test or a skip
is not approval to replace the installed compositor.

For a manual nested trial, set RUSTWOOD_BINARY to the Release binary and run
scripts/run-nested.sh. Test plain click focus and optional pointer focus, all
configured keybindings, drag/resize constraints and release handling, fullscreen
over a layer-shell panel, geometry restoration, minimized-window restoration,
workspace focus isolation and window transfer. The parent compositor can consume
Super combinations; use a local Rustwood test config if needed.

Before claiming daily-use compatibility, test Kitty, Fuzzel, Firefox, GTK and Qt
with popups/menus, clipboard and primary selection, XWayland windows and menus,
Island, Chroma and awww independently. Test a chosen screen locker, including
client death, a replacement locker and physical input during lock. Test the
chosen portal and PipeWire screen sharing in a real application.

After a successful checked upgrade, select the existing Rustwood WM entry at the
next voluntary SDDM login. Do not restart SDDM from an active session. Test the
T470 and T480 separately: native output, external 60/144 Hz displays, mixed DPI,
connect/disconnect, output disable/enable, suspend/resume and VT switching. Confirm
that window placement remains reachable and other installed sessions still work.

For physical-session measurements, record exact Release hash, model/CPU/GPU,
output modes, renderer, clients, panel/wallpaper services, and sample duration.
Measure `/proc/PID/statm` RSS and differences of `/proc/PID/stat` utime+stime over
at least 60 seconds after startup; report percent of one CPU core. Sample IPC
status before and after to count frame callbacks and actual buffer commits.
Repeat with one opaque fullscreen client and collect presentation evidence for
direct scanout. A headless test is not this measurement. Manual input latency
and frame pacing also remain separate from idle CPU.

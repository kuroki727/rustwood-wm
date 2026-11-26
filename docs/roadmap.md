# Roadmap

Rustwood currently implements floating windows, an infinite canvas, fullscreen,
Overview, layer-shell and frame-driven camera smoothing with optional inertia.
The initial public snapshot has user-reported DRM/SDDM acceptance for camera
motion. The following work remains planned:

1. Expand hardware/client coverage: hotplug, mixed refresh/DPI, VT/resume,
   popup grabs, slow-client resize and leak detection outside ptrace.
2. Profile large canvas scenes and improve resize configure tracking, output
   policy, decorations and window rules.
3. Add transactional configuration reload with schema/version diagnostics.
4. Define a permission-restricted local IPC interface and CLI.
5. Build optional Lua scripting on a versioned action/event API.
6. Add workspaces and optional tiling while retaining floating defaults.
7. Extend desktop/portal protocols and consider optional XWayland.
8. Consider optional theme and shell integrations through stable interfaces.

This list is a direction, not a commitment to release dates or implemented APIs.

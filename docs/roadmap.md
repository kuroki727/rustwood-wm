# Roadmap

1. **Foundation validation (current gate).** Compiler/API validation against installed wlroots 0.20.2 and headless core
   lifecycle checks pass. The complete Debug real-client suite passed outside
   the sandbox (20/20). Complete the external sanitizer matrix, then manually
   exercise nested input, popups and Kitty.
   No release until the manual checklist passes. Audit slow-client resize,
   multi-output removal, popup-grab focus and shutdown paths before broad use.
2. **Reliable floating desktop.** Improve resize configure tracking and anchoring,
   output placement/scaling policy, focus edge cases, decorations and window
   rules. Define stable window identities and rule precedence.
3. **Configuration transactions.** Safe live reload, prepared XKB keymaps, schema
   versioning, diagnostics, atomic application and rollback, environment profiles.
4. **Local control API.** Permission-restricted Unix domain socket IPC, bounded
   command framing, state subscriptions and a small CLI. Serialize access through
   the main event loop; never expose implementation pointers.
5. **Lua scripting.** A versioned action/event API, script lifetime management,
   limits/error isolation and reload semantics built on the same transactions.
6. **Workspaces and layout policies.** Workspaces first, then optional tiling
   layouts, preserving floating as the default. Add rule integration and tests
   for focus/visibility transitions across output changes.
7. **Desktop protocols.** Layer shell with usable output areas, optional
   server-side decorations, optional XWayland with an isolated lifecycle;
   extend input/data-device protocols based on tested client needs.
8. **Presentation.** Frame-scheduled animations, interruption policies, reduced
   motion and measured performance/latency budgets.
9. **Optional ecosystem.** Chroma theme events and Island state/action adapters
   over stable IPC. Neither project is modified or required by the compositor.
10. **Configuration UI and environment distribution.** GUI editor using the
    shared schema/check/apply API, profiles, preview/rollback, explicit
    user-controlled session installation and packaging after stability review.

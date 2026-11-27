# Accepted floating Release

Generated from a successful current-source receipt at 2026-11-27 08:36:36 UTC.
Code commit: `46fe8290f95bb282cb4efd8f9c7cf868aed899e8`. Release SHA-256: `08df7d68e6ba5ab0d2c05cabb28d03923239d1afd62c22baceb8157f6251459d`.

| Build | Scope | Tests | PASS | FAIL | SKIP |
| --- | --- | ---: | ---: | ---: | ---: |
| release | complete suite | 29 | 29 | 0 | 0 |
| address | complete suite | 29 | 29 | 0 | 0 |
| debug | scene-lifetime, runtime-integration | 2 | 2 | 0 | 0 |
| undefined | scene-lifetime, runtime-integration | 2 | 2 | 0 | 0 |
| nested | real Wayland/GPU session | — | 0 | 0 | 0 |

Release and ASan ran the complete mandatory suite. Debug and UBSan reran the
changed scene-lifetime and real-client runtime integration paths. Nested tested
the same Release with actual Wayland/X11 clients, lock/crash/recovery, IPC/reload,
workspace/state changes, idle counters and clean shutdown. LSan remained enabled;
the exact documented external Mesa leak is excepted only in the two isolated
renderer probes. See [exception scope](lsan-egl-exception.md).

Actual nested process measurements (RSS includes graphics-driver memory; percent
CPU refers to one core, sampled for three seconds):

```json
[
  {
    "mode": "nested-startup",
    "rss_mib": 256.0078125,
    "clients": "none, lazy XWayland not started"
  },
  {
    "mode": "nested",
    "rss_mib": 257.06640625,
    "seconds": 3.000072836999607,
    "cpu_percent_one_core": 0.0,
    "idle_frame_callbacks": 0,
    "idle_buffer_commits": 0
  }
]
```

Installation: verified installed bytes.
Binary: `/usr/local/libexec/rustwood-wm`. Session: `/usr/share/wayland-sessions/rustwood-wm.desktop`.

Rollback: `sudo /home/kuroki/Projects/rustwood-wm/local/redesign/upgrade-20261127-133636/rollback.sh`.

Unverified hardware/session scenarios: physical DRM/scanout, physical 60/144 Hz and mixed DPI, SDDM login, T480, suspend/VT.
No SDDM settings, Niri, Island or Chroma were modified; the current session was not restarted.

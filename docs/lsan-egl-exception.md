# Scoped exception: Mesa EGL initialization retention

The external T470 runs reproduced **exactly 165778 bytes in 1242 allocations**
in a minimal executable linked only against wlroots/Wayland (no Rustwood object
files). One and three renderer init/destroy cycles, reverse backend/renderer
teardown and Mesa-only EGL vendor selection produced the same report. The
allocations do not grow with cycles. All direct roots are inside Mesa EGL;
Rustwood's scene shutdown SEGV is a different defect and is never excepted.

Evidence is retained in local/redesign/external-history/second-failure-20261127:
`driver-repeated.log`, `driver-renderer-first.log`, `driver-mesa-only.log` and
`address-tests.json`. These are complete reports, not a fabricated clean run.

The exception in tests/lsan_scope.py accepts only the recorded report signature:

- Installed `/usr/lib/libEGL_mesa.so.0` ELF Build ID must equal
  `57e7d53a44876bb60316cee47610837728bb1cef` (Mesa 26.2.7-arch1.1 in the evidence).
- The only two direct roots are 368 and 32 bytes, with first caller frames in
  that same Mesa library/build at offsets 0x1a8cb and 0x10b16 respectively.
- The complete report totals must remain exactly 165778 bytes / 1242 allocations.
- A normal-completion marker must prove that all explicit renderer/backend/
  display destruction finished before process-exit LSan inspection.
- No other AddressSanitizer error or UBSan runtime error may be present.

It is applied only to `wlroots-renderer-probe` and the isolated
`headless-driver --renderer-fallback`. The wrapper runs LSan normally, retains
its complete stderr and prints **DOCUMENTED EXTERNAL LSan EXCEPTION** when the
exact known report is accepted. It does not globally disable LSan, install a broad
module suppression or ignore new allocations. Additional bytes/roots, a different
library version, UAF/SEGV or missing completion marker still fail. A changed Mesa
build gets no exception until independently investigated.

This exact-report classification is narrower than `leak:libEGL_mesa.so.0`: even
one extra byte fails the signature check. `lsan-exception-policy` includes negative
controls for Rustwood roots, extra leaks, changed offsets/build ID, ASan and UB.
Historical raw reports also match the fingerprint when evaluated as fixtures with
the required normal-completion marker; that fixture check is not represented as
a fresh successful hardware test.

All other tests, including real-client runtime integration, scene ownership,
input/window lifecycle and configuration, run with LSan fully active and no
exception. The full and focused external runners force detect_leaks=1 and remove
inherited LSAN_OPTIONS, preventing caller suppressions from masking defects.
The system Mesa, NVIDIA, wlroots and the running Niri session are not modified.

Remove or re-evaluate this exception after the library changes. The underlying
external retention is documented, not claimed fixed inside Rustwood.

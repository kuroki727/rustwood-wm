#!/usr/bin/env python3
from lsan_scope import MARKER, MESA_BUILD_ID, known_external_report
roots = ''.join(f'\nDirect leak of {size} byte(s) in 1 object(s) allocated from:\n'
                f'    #0 0x100 in calloc (/usr/lib/libasan.so.8+0x1)\n'
                f'    #1 0x200 (/usr/lib/libEGL_mesa.so.0+0x{offset}) (BuildId: {MESA_BUILD_ID})\n'
                for size,offset in ((368,'1a8cb'),(32,'10b16')))
sample = MARKER + '\n==1==ERROR: LeakSanitizer: detected memory leaks\n' + roots + '\nSUMMARY: AddressSanitizer: 165778 byte(s) leaked in 1242 allocation(s).\n'
assert known_external_report(sample)
for bad in (
    sample.replace(MARKER,''), sample.replace(MESA_BUILD_ID,'different-build'),
    sample.replace('165778','165779'), sample.replace('1242','1243'),
    sample.replace('1a8cb','another_offset'),
    sample + 'ERROR: AddressSanitizer: heap-use-after-free',
    sample + 'runtime error: signed integer overflow',
    sample.replace('libEGL_mesa.so.0','rustwood-wm'),
    sample.replace('\nSUMMARY:', '\nDirect leak of 1 byte(s) in 1 object(s) allocated from:\n #1 Rustwood\nSUMMARY:')
):
    assert not known_external_report(bad),bad
print('PASS: exact external report allowed; Rustwood leaks, new bytes/roots, changed library, UB and ASan errors rejected')

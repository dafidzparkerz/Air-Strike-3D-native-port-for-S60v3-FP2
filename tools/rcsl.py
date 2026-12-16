# SPDX-License-Identifier: GPL-3.0-or-later
# Air Strike 3D native port for S60v3 FP2 - Copyright (C) 2026 dafidzparkerz
# This program is free software under the GNU GPL v3 or later; see LICENSE.
"""RCSL (Air Strike 3D compiled script) reader + disassembler. Format from AirStrike3D.exe 0x41cf91 / VM 0x41a610."""
import struct, sys
OPS = {0:'end',1:'mul',2:'div',3:'add',4:'sub',5:'and',6:'or',7:'lor',8:'land',9:'eq',0xa:'ne',0xb:'gt',0xc:'lt',
       0xd:'ge',0xe:'le',0xf:'not',0x10:'neg',0x11:'mov',0x12:'lea',0x13:'push',0x14:'pop',0x15:'alloc',
       0x16:'nop16',0x17:'nop17',0x18:'ret',0x19:'jnz',0x1a:'jz',0x1b:'jmp',0x1c:'call',0x1d:'wcall',0x1e:'setwait'}
def load(path):
    d = open(path, 'rb').read()
    h = struct.unpack_from('<4s13i', d, 0)
    s = dict(magic=h[0], h4=h[1], ncash=h[2], ndefs=h[3], nfunc=h[4], ndata=h[5], memsize=h[6], strgsize=h[7], ncode=h[8], entries=list(h[9:14]))
    p = 0x38
    s['cash'] = []; s['defs'] = []; s['funcs'] = []; s['data'] = []; s['strg'] = b''; s['code'] = []
    while p + 8 <= len(d):
        tag, size = d[p:p+4], struct.unpack_from('<I', d, p+4)[0]; p += 8; q = p
        if tag == b'CASH':
            for _ in range(s['ncash']):
                kind = d[q]; n = d[q+1]; s['cash'].append((kind, d[q+2:q+2+n].split(b'\0')[0].decode('latin1'))); q += 2 + n
        elif tag in (b'DEFS', b'FUNC'):
            lst = s['defs'] if tag == b'DEFS' else s['funcs']
            for _ in range(s['ndefs'] if tag == b'DEFS' else s['nfunc']):
                n = d[q]; lst.append(d[q+1:q+1+n].split(b'\0')[0].decode('latin1')); q += 1 + n
        elif tag == b'DATA':
            s['data'] = [struct.unpack_from('<ii', d, q + 8*k) for k in range(s['ndata'])]
            if s['ndata'] == 0: size = size
        elif tag == b'STRG':
            s['strg'] = d[q:q+s['strgsize']]
        elif tag == b'CODE':
            s['code'] = [struct.unpack_from('<BBiii', d, q + 14*k) for k in range(s['ncode'])]
            size = 14 * s['ncode']
        p = q if tag in (b'CASH', b'DEFS', b'FUNC') else p + size
    return s
def fmt_op(s, v, imm, deref, op):
    if imm: return '#%g' % struct.unpack('<f', struct.pack('<i', v))[0]
    if v < 0 and op not in (0x15, 0x1b, 0x1c, 0x1d):
        r = '$' + (s['defs'][-v-1] if -v-1 < len(s['defs']) else '?%d' % v)
    else: r = 'm%d' % v
    return ('*' + r) if deref else r
def disasm(s):
    out = []
    for i, (op, mode, a, b, c) in enumerate(s['code']):
        name = OPS.get(op, 'op%x' % op)
        if op in (0x19, 0x1a): txt = '%s %s, ->%d' % (name, fmt_op(s, a, mode & 1, mode & 2, op), i + b)
        elif op == 0x1b: txt = 'jmp ->%d' % (i + a)
        elif op in (0x1c, 0x1d):
            tgt = ('@' + s['funcs'][-a-1]) if a < 0 else ('sub_%d' % a)
            txt = '%s %s -> %s' % (name, tgt, fmt_op(s, b, mode & 0x10, mode & 0x20, 0))
        elif op == 0x12: txt = 'lea %s = &%s[%d]' % (fmt_op(s, c, 0, mode & 0x80, 0), fmt_op(s, a, mode & 1, mode & 2, op), b)
        elif op == 0x11: txt = 'mov %s = %s' % (fmt_op(s, a, mode & 1, mode & 2, op), fmt_op(s, b, mode & 0x10, mode & 0x20, op))
        elif op in (0x13, 0x18, 0x1e, 0xf, 0x10): txt = '%s %s' % (name, fmt_op(s, a, mode & 1, mode & 2, op)) + ('' if op in (0x13, 0x18, 0x1e) else ' -> ' + fmt_op(s, c, 0, mode & 0x80, 0))
        elif op == 0x14: txt = 'pop -> %s' % fmt_op(s, b, 0, mode & 0x20, op)
        elif op == 0x15: txt = 'alloc %d -> %s' % (a, fmt_op(s, c, 0, mode & 0x80, 0))
        elif op == 0: txt = 'end'
        else: txt = '%s %s = %s, %s' % (name, fmt_op(s, c, 0, mode & 0x80, 0), fmt_op(s, a, mode & 1, mode & 2, op), fmt_op(s, b, mode & 0x10, mode & 0x20, op))
        out.append('%4d  %s' % (i, txt))
    return out
if __name__ == '__main__':
    s = load(sys.argv[1])
    print({k: v for k, v in s.items() if k not in ('code', 'strg')}); print('strg', s['strg'])
    print('\n'.join(disasm(s)))

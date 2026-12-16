# SPDX-License-Identifier: GPL-3.0-or-later
# Air Strike 3D native port for S60v3 FP2 - Copyright (C) 2026 dafidzparkerz
# This program is free software under the GNU GPL v3 or later; see LICENSE.
"""Air Strike 3D .hsc (HMAP v2) parser - from AirStrike3D.exe 0x409120."""
import struct, sys
CELL = 40.0
def load(path):
    d = open(path, 'rb').read(); p = 0
    magic, ver, W, H, nobj, nmodels, nitems = struct.unpack_from('<4sIIIIII', d, 0); p = 0x1c
    assert magic == b'HMAP' and ver == 2
    def pstr():
        nonlocal p
        n = d[p]; s = d[p+1:p+1+n].split(b'\0')[0].decode('latin1'); p += 1 + n; return s
    models = [pstr() for _ in range(nmodels)]
    items = [pstr() for _ in range(nitems)]
    cells = d[p:p + W*H*4]; p += W*H*4
    objs = []
    for _ in range(nobj):
        model, x, y, b6, item, w8 = struct.unpack_from('<HHHBBH', d, p); p += 10
        if d[p]: script = pstr()
        else: script = None; p += 1
        extra = struct.unpack_from('<h', d, p)[0]; p += 2
        npts = w8                                  # waypoints: int cx, int cy, int flag, 5 floats (cell units, x40 in game)
        pts = [struct.unpack_from('<iii5f', d, p + 32*k) for k in range(npts)]; p += 32*npts
        objs.append(dict(model=models[model] if model < len(models) else model, x=x, y=y, b6=b6,
                         item=items[item-1] if item else None, extra=extra, script=script, path=pts))
    return dict(W=W, H=H, models=models, items=items, cells=cells, objs=objs, end=(p, len(d)))
if __name__ == '__main__':
    for f in sys.argv[1:]:
        m = load(f); print(f.split('/')[-1], m['W'], m['H'], len(m['objs']), 'end', m['end'])

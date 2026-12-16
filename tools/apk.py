# SPDX-License-Identifier: GPL-3.0-or-later
# Air Strike 3D native port for S60v3 FP2 - Copyright (C) 2026 dafidzparkerz
# This program is free software under the GNU GPL v3 or later; see LICENSE.
"""Air Strike 3D .apk extractor (format from AirStrike3D.exe 0x402d10 / 0x403400).
header: f32 version(1.0), u32 magic 0x9999, u32 dir_offset, u32 count, u8 key[1024]
dir   : count * {char name[64]; u32 offset; u32 size; u32 encrypted}  XOR key[i % 1024]
data  : XOR key[(pos_in_file) % 1024] when encrypted"""
import struct, sys, os
def entries(path):
    d = open(path, 'rb').read()
    _, magic, off, n = struct.unpack_from('<fIII', d, 0)
    key = d[0x10:0x410]
    dd = bytes(b ^ key[i % 1024] for i, b in enumerate(d[off:off + n * 0x4c]))
    for k in range(n):
        name, o, s, enc = struct.unpack_from('<64sIII', dd, k * 0x4c)
        name = name.split(b'\0')[0].decode('latin1').replace('\\', '/')
        data = d[o:o + s]
        if enc: data = bytes(b ^ key[i % 1024] for i, b in enumerate(data))
        yield name, data
if __name__ == '__main__':
    out = sys.argv[1]
    for p in sys.argv[2:]:
        n = 0
        for name, data in entries(p):
            fn = os.path.join(out, name)
            os.makedirs(os.path.dirname(fn), exist_ok=True)
            open(fn, 'wb').write(data); n += 1
        print(p, n, 'files')

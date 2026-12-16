#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Air Strike 3D native port for S60v3 FP2 - Copyright (C) 2026 dafidzparkerz
# This program is free software under the GNU GPL v3 or later; see LICENSE.
"""Builds data/ui.dat (splash logos, title, menu text, end screens) from the user's own Air Strike 3D files.
   format: 'AWUI' u32 count, then per image: name[16] u16 w u16 h, w*h u16 RGB565, w*h u8 alpha"""
import struct, sys, io, os
from PIL import Image
import pefile

GAME = sys.argv[1] if len(sys.argv) > 1 else '/home/df/Air Strike 3D'
EXT = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(__file__), '..', 'extracted')
OUT = sys.argv[3] if len(sys.argv) > 3 else os.path.join(os.path.dirname(__file__), '..', 'data', 'ui.dat')

def tga(p): return Image.open(os.path.join(EXT, p)).convert('RGBA')

def exe_bitmap(rid):
    pe = pefile.PE(os.path.join(GAME, 'AirStrike3D.exe'))
    for t in pe.DIRECTORY_ENTRY_RESOURCE.entries:
        if t.struct.Id != 2: continue
        for e in t.directory.entries:
            if e.id != rid: continue
            l = e.directory.entries[0]
            bmp = pe.get_data(l.data.struct.OffsetToData, l.data.struct.Size)
            bisz = struct.unpack('<I', bmp[:4])[0]
            hdr = struct.pack('<2sIHHI', b'BM', 14 + len(bmp), 0, 0, 14 + bisz)
            return Image.open(io.BytesIO(hdr + bmp)).convert('RGBA')

def black_to_alpha(im):
    """images drawn on black (rendered additively in the original) -> keep as RGB, alpha = 255"""
    return im

def rows(im, n):
    """split a menu sheet into n text rows using the alpha (or luminance) profile"""
    a = im.split()[3] if im.mode == 'RGBA' else im.convert('L')
    w, h = im.size
    prof = [sum(a.getpixel((x, y)) > 40 for x in range(w)) for y in range(h)]
    out, y = [], 0
    while y < h and len(out) < n:
        while y < h and prof[y] == 0: y += 1
        y0 = y
        while y < h and prof[y] > 0: y += 1
        if y - y0 > 4: out.append((y0, y))
    return out

images = []
def add(name, im):
    images.append((name, im))

def fit(im, w, h):
    s = min(w / im.width, h / im.height)
    return im.resize((max(1, int(im.width * s + 0.5)), max(1, int(im.height * s + 0.5))), Image.LANCZOS)

# splash logos (shown by the original before the menu: GameHouseLogo.tga, then gfx/logo.tga)
gh = os.path.join(GAME, 'data', 'gfx', 'GameHouseLogo.tga')
if os.path.exists(gh): add('gh', fit(Image.open(gh).convert('RGBA'), 200, 200))
dv = tga('gfx/logo.tga').crop((0, 0, 174, 256)); dv = dv.crop(dv.getbbox())
add('divo', fit(dv, 220, 220))

# title: the red "Air Strike 3D" logo at the top of the launcher bitmap (exe resource 123)
title = exe_bitmap(123)
if title is not None:
    t = title.crop((0, 0, title.width, 56))
    bb = t.convert('L').point(lambda v: 255 if v > 30 else 0).getbbox()
    t = t.crop(bb)
    add('title', fit(t, 300, 60))

# main menu text: mmenu_1 (gold, alpha) and mmenu_2 (red glow on black)
m1, m2 = tga('menu/mmenu_1.tga'), tga('menu/mmenu_2.tga')
names = ['start', 'scores', 'options', 'info', 'exit', 'resume', 'quit']
r1 = rows(m1, 7)
for nm, (y0, y1) in zip(names, r1):
    a = m1.crop((0, y0, 256, y1)); b = m2.crop((0, y0, 256, y1))
    bb = a.getbbox(); a = a.crop((bb[0], 0, bb[2], a.height)); b = b.crop((bb[0], 0, bb[2], b.height))
    sc = 0.78
    add('m_' + nm, a.resize((int(a.width * sc), int(a.height * sc)), Image.LANCZOS))
    b = b.resize((int(b.width * sc), int(b.height * sc)), Image.LANCZOS)
    b.putalpha(255)
    add('h_' + nm, b)

# big captions
for nm, f in (('gameover', 'menu/gameover_3.tga'), ('complete', 'menu/miscompl_1.tga'), ('topscores', 'menu/topscores_1.tga')):
    im = tga(f); bb = im.getbbox(); im = im.crop(bb)
    add(nm, fit(im, 260, 110))
ld = tga('menu/loading.tga'); ld.putalpha(255)
add('loading', fit(ld, 240, 240))

def rgb565(r, g, b): return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)

with open(OUT, 'wb') as f:
    f.write(b'AWUI' + struct.pack('<I', len(images)))
    for name, im in images:
        im = im.convert('RGBA')
        px = im.load(); w, h = im.size
        f.write(name.encode().ljust(16, b'\0') + struct.pack('<HH', w, h))
        f.write(b''.join(struct.pack('<H', rgb565(*px[x, y][:3])) for y in range(h) for x in range(w)))
        f.write(bytes(px[x, y][3] for y in range(h) for x in range(w)))
        print(name, w, h)
print('wrote', OUT, os.path.getsize(OUT))

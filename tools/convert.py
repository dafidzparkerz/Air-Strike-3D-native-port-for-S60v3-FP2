# SPDX-License-Identifier: GPL-3.0-or-later
# Air Strike 3D native port for S60v3 FP2 - Copyright (C) 2026 dafidzparkerz
# This program is free software under the GNU GPL v3 or later; see LICENSE.
"""Convert one Air Strike 3D mission (from the user's own extracted game data) to the
compact E72 format.  usage: convert.py <extracted_dir> <mission_index 0-based> <out.aw>

World axes: original data is Z-up (x = col*40, y = row*40, z = height).
Device engine is Y-up left-handed: (x, height, row*40)  -> swapping two axes keeps winding.
"""
import sys, os, re, struct, math
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import hmap
from PIL import Image

CELL = 40.0
CHUNK_TEX = 256           # composite terrain texture per 32x32-cell chunk (same as original)
MODEL_TEX = 64
BAND_ROWS = 8             # culling band height in cells

def rgb565(r, g, b):
    r = max(0, min(255, int(r))); g = max(0, min(255, int(g))); b = max(0, min(255, int(b)))
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)

# ---------------- text definition parsing ----------------
def parse_blocks(text):
    text = re.sub(r'//[^\n]*', '', text)
    out = []
    for m in re.finditer(r'\{', text):
        pass
    i = 0; n = len(text)
    tok = re.compile(r'"[^"]*"|\{|\}|[^\s{}"]+')
    toks = tok.findall(text)
    k = 0
    while k < len(toks):
        if k + 1 < len(toks) and toks[k + 1] == '{':
            name = toks[k]; k += 2; body = []
            depth = 1
            while k < len(toks) and depth:
                if toks[k] == '{': depth += 1
                elif toks[k] == '}': depth -= 1
                if depth: body.append(toks[k])
                k += 1
            out.append((name, body))
        else:
            k += 1
    return out

def load_objdefs(root):
    defs = {}
    d = os.path.join(root, 'objects')
    for f in sorted(os.listdir(d)):
        for name, body in parse_blocks(open(os.path.join(d, f), encoding='latin1').read()):
            props = {}
            for i, t in enumerate(body):
                if t in ('model', 'skin', 'blend', 'script') and i + 1 < len(body):
                    props.setdefault(t, body[i + 1].strip('"'))
                if t in ('flag', 'rflag') and i + 1 < len(body):
                    props.setdefault(t + 's', []).append(body[i + 1])
            props['_body'] = body
            defs[name.lower()] = props
    return defs

def load_missions(root):
    txt = open(os.path.join(root, 'maps', 'levels.txt'), encoding='latin1').read()
    res = []
    for _, body in parse_blocks('x ' + txt.replace('}\n\n{', '}\nx {')):
        m = {}
        i = 0
        while i < len(body):
            k = body[i]; vals = []
            i += 1
            while i < len(body) and (body[i].startswith('"') or re.match(r'^-?[\d.]+$', body[i])):
                vals.append(body[i].strip('"')); i += 1
            m[k] = vals
        res.append(m)
    return res

# ---------------- textures ----------------
class Bank:
    def __init__(s, root): s.root = root; s.keys = []; s.blobs = []
    def path(s, p):
        p = p.replace('\\', '/')
        full = os.path.join(s.root, p)
        if os.path.exists(full): return full
        # case-insensitive fallback
        d, f = os.path.split(full)
        if os.path.isdir(d):
            for x in os.listdir(d):
                if x.lower() == f.lower(): return os.path.join(d, x)
        return None
    def add_image(s, key, im, alpha_test):
        if key in s.keys: return s.keys.index(key)
        w, h = im.size
        px = list(im.convert('RGBA').getdata())
        has_a = alpha_test and any(a < 128 for (_, _, _, a) in px)
        blob = struct.pack('<HHBB2x', w, h, 1 if has_a else 0, 0)
        blob += b''.join(struct.pack('<H', rgb565(r, g, b)) for (r, g, b, a) in px)
        if has_a: blob += bytes(a for (_, _, _, a) in px)
        s.keys.append(key); s.blobs.append(blob)
        return len(s.keys) - 1
    def get(s, relpath, size=MODEL_TEX, alpha_test=True):
        full = s.path(relpath)
        if not full: print('  missing texture', relpath); return -1
        im = Image.open(full).convert('RGBA')
        w = min(size, 1 << (im.width.bit_length() - 1)); h = min(size, 1 << (im.height.bit_length() - 1))
        im = im.resize((w, h), Image.LANCZOS)
        return s.add_image(relpath.lower().replace('\\', '/') + ('#a' if alpha_test else ''), im, alpha_test)

# ---------------- MDL ----------------
def load_mdl(path):
    d = open(path, 'rb').read()
    magic, ver, smooth = struct.unpack_from('<4sII', d, 0)
    assert magic == b'MDL!', path
    tex = d[12:76].split(b'\0')[0].decode('latin1')
    nv, nuv, nt, nn, ntag = struct.unpack_from('<5I', d, 0x4c)
    p = 0x78
    V = [struct.unpack_from('<3f', d, p + 12 * i) for i in range(nv)]; p += 12 * nv
    UV = [struct.unpack_from('<2f', d, p + 8 * i) for i in range(nuv)]; p += 8 * nuv
    T = [struct.unpack_from('<6H', d, p + 12 * i) for i in range(nt)]; p += 12 * nt
    N = [struct.unpack_from('<3f', d, p + 12 * i) for i in range(nn)]; p += 12 * nn
    tags = {}
    for i in range(ntag):
        name = d[p:p + 32].split(b'\0')[0].decode('latin1'); vals = struct.unpack_from('<6f', d, p + 32)
        tags[name] = vals; p += 56
    # smooth vertex normals from faces (file normals are unnormalised accumulations)
    acc = [[0.0, 0.0, 0.0] for _ in V]
    for (a, b, c, _, _, _) in T:
        if max(a, b, c) >= nv: continue
        pa, pb, pc = V[a], V[b], V[c]
        e1 = (pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2]); e2 = (pc[0] - pa[0], pc[1] - pa[1], pc[2] - pa[2])
        n = (e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0])
        for i in (a, b, c):
            acc[i][0] += n[0]; acc[i][1] += n[1]; acc[i][2] += n[2]
    N = [norm(tuple(x)) for x in acc]
    return dict(tex=tex, V=V, UV=UV, T=T, N=N, smooth=smooth, tags=tags)

def norm(v):
    l = math.sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]) or 1
    return (v[0] / l, v[1] / l, v[2] / l)

class World:
    def __init__(s): s.v = []; s.t = []
    def vert(s, x, y, z, u, v, col, lum):
        s.v.append((x, y, z, u, v, col, lum)); return len(s.v) - 1

def model_skin(root, objdef, mdl, mdlpath):
    if objdef and 'skin' in objdef: return objdef['skin']
    base = os.path.basename(mdl['tex'].replace('\\', '/'))
    return os.path.join(os.path.dirname(mdlpath), base)

def main():
    root, idx, out = sys.argv[1], int(sys.argv[2]), sys.argv[3]
    mission = load_missions(root)[idx]
    print('mission:', mission['name'][0])
    m = hmap.load(os.path.join(root, mission['map'][0].replace('\\', '/')))
    W, H = m['W'], m['H']
    hmin, hmax = float(mission['hmin'][0]), float(mission['hmax'][0])
    fog = [float(x) for x in mission.get('fog', ['0.5', '0.5', '0.5', '600', '900'])]
    sun = [float(x) for x in mission['sun']]
    sun_col, sun_dir, amb = sun[0:3], norm(sun[3:6]), sun[6:9]
    water = mission.get('water')
    texdir = mission['textures'][0].replace('\\', '/')
    cells = m['cells']
    hb = lambda c, r: cells[(min(max(r, 0), H - 1) * W + min(max(c, 0), W - 1)) * 4]
    height = lambda c, r: hmin + hb(c, r) / 255.0 * (hmax - hmin)
    bank = Bank(root)
    world = World()
    bands = [[] for _ in range((H + BAND_ROWS - 1) // BAND_ROWS)]   # triangle lists per band

    def light(n, two_sided=False):
        # n in original Z-up space (GL fixed-function: ambient + diffuse)
        d = n[0] * sun_dir[0] + n[1] * sun_dir[1] + n[2] * sun_dir[2]
        d = abs(d) if two_sided else max(0.0, d)
        return [min(1.0, amb[i] + sun_col[i] * d) for i in range(3)]

    # ---- terrain: composite texture per 32-row chunk (original 0x417350: t = h/86 blends texture1..4)
    layers = [Image.open(bank.path('%s/texture%d.tga' % (texdir, i + 1))).convert('RGB') for i in range(4)]
    layers = [l.resize((CHUNK_TEX, CHUNK_TEX), Image.LANCZOS).load() for l in layers]
    nchunks = (H + 31) // 32
    chunk_tex = []
    for ch in range(nchunks):
        im = Image.new('RGB', (CHUNK_TEX, CHUNK_TEX)); px = im.load()
        s = CHUNK_TEX / 32.0
        for py in range(CHUNK_TEX):
            fy = ch * 32 + py / s
            r0 = int(math.floor(fy)); fr = fy - r0
            for pxx in range(CHUNK_TEX):
                fx = pxx / s; c0 = int(math.floor(fx)); fc = fx - c0
                h = (hb(c0, r0) * (1 - fc) * (1 - fr) + hb(c0 + 1, r0) * fc * (1 - fr) +
                     hb(c0, r0 + 1) * (1 - fc) * fr + hb(c0 + 1, r0 + 1) * fc * fr)
                t = h * 0.0116279; i0 = int(math.floor(t)); i1 = min(3, int(math.ceil(t))); f = t - i0
                a = layers[min(i0, 3)][pxx, py]; b = layers[i1][pxx, py]
                # baked sun lighting (same formula as the per-vertex terrain light)
                hx = (hb(c0 + 1, r0) - hb(c0 - 1, r0)) * (hmax - hmin) / 255.0
                hy = (hb(c0, r0 + 1) - hb(c0, r0 - 1)) * (hmax - hmin) / 255.0
                col = light(norm((-hx, -hy, 2 * CELL)))
                lum = sum(col) / 3
                px[pxx, py] = tuple(min(255, int((a[k] * (1 - f) + b[k] * f) * lum)) for k in range(3))
        chunk_tex.append(bank.add_image('chunk%d' % ch, im, False))
    # vertex grid
    vid = {}
    for r in range(H + 1):
        for c in range(W + 1):
            dx = height(c + 1, r) - height(c - 1, r); dy = height(c, r + 1) - height(c, r - 1)
            n = norm((-dx, -dy, 2 * CELL))
            ch = min(r // 32, nchunks - 1)
            vid[(c, r, ch)] = world.vert(c * CELL, height(c, r), r * CELL, c / 32.0, (r - ch * 32) / 32.0, 0, 255)
    for r in range(H):
        ch = r // 32
        for c in range(W):
            def V(cc, rr):
                key = (cc, rr, ch)
                if key not in vid:
                    dx = height(cc + 1, rr) - height(cc - 1, rr); dy = height(cc, rr + 1) - height(cc, rr - 1)
                    col = light(norm((-dx, -dy, 2 * CELL)))
                    vid[key] = world.vert(cc * CELL, height(cc, rr), rr * CELL, cc / 32.0, (rr - ch * 32) / 32.0, 0, 255)
                return vid[key]
            a, b, cc_, d = V(c, r), V(c + 1, r), V(c + 1, r + 1), V(c, r + 1)
            bands[r // BAND_ROWS].append((a, cc_, b, chunk_tex[ch], 0))
            bands[r // BAND_ROWS].append((a, d, cc_, chunk_tex[ch], 0))
    # ---- road / helipad tiles (original 0x417790): cell bytes 1..3 = set, index, rotation
    tilesets = {}
    for r in range(H):
        for c in range(W):
            ts, ti, rot = cells[(r * W + c) * 4 + 1:(r * W + c) * 4 + 4]
            if not ts: continue
            if ts not in tilesets:
                p = bank.path('tiles/tiles%d.tga' % ts)
                tilesets[ts] = Image.open(p).convert('RGBA')
            sheet = tilesets[ts]; per = sheet.width // 64
            tx, ty = (ti % per) * 64, (ti // per) * 64
            tile = sheet.crop((tx, ty, tx + 64, ty + 64)).resize((32, 32), Image.LANCZOS)
            tid = bank.add_image('tile%d_%d' % (ts, ti), tile, True)
            uv = [(0, 0), (1, 0), (1, 1), (0, 1)]
            k = {0: 0, 3: 1, 6: 2, 9: 3}.get(rot, 0)
            uv = uv[k:] + uv[:k]
            lift = 0.6
            corners = [(c, r), (c + 1, r), (c + 1, r + 1), (c, r + 1)]
            ids = []
            for (cc, rr), (u, v) in zip(corners, uv):
                dx = height(cc + 1, rr) - height(cc - 1, rr); dy = height(cc, rr + 1) - height(cc, rr - 1)
                col = light(norm((-dx, -dy, 2 * CELL)))
                ids.append(world.vert(cc * CELL, height(cc, rr) + lift, rr * CELL, u, v, 0, int(255 * sum(col) / 3)))
            bands[r // BAND_ROWS].append((ids[0], ids[2], ids[1], tid, 1))
            bands[r // BAND_ROWS].append((ids[0], ids[3], ids[2], tid, 1))
    # ---- water (alpha 50%) per band
    water_info = None
    if water:
        wtex = bank.get(water[0], 64, False); wl = float(water[1])
        water_info = (wl,)
        for bi in range(len(bands)):
            r0, r1 = bi * BAND_ROWS, min(H, (bi + 1) * BAND_ROWS)
            if all(height(c, r) > wl + 1 for r in range(r0, r1 + 1) for c in range(W + 1)): continue
            ids = [world.vert(x * CELL, wl, y * CELL, x / 4.0, y / 4.0, 0, 230) for (x, y) in ((0, r0), (W, r0), (W, r1), (0, r1))]
            bands[bi].append((ids[0], ids[2], ids[1], wtex, 8))
            bands[bi].append((ids[0], ids[3], ids[2], wtex, 8))
    # ---- static map objects
    defs = load_objdefs(root)
    cache = {}
    dyn = []
    skipped = {}
    for o in m['objs']:
        name = str(o['model']).lower()
        od = defs.get(name)
        if not od or 'model' not in od:
            skipped[name] = skipped.get(name, 0) + 1; continue
        if 'script' in od: continue          # scripted objects are spawned as live entities (objects.awo)
        mp = od['model'].replace('\\', '/')
        full = bank.path(mp)
        if not full: skipped[name] = skipped.get(name, 0) + 1; continue
        if mp not in cache: cache[mp] = load_mdl(full)
        mdl = cache[mp]
        alpha = 1 if od.get('blend') == 'BLEND_ALPHA' else 0
        tex = bank.get(model_skin(root, od, mdl, mp), MODEL_TEX, bool(alpha))
        flags = od.get('flags', [])
        enemy = 'enemy' in od['_body'] or 'touch' in od['_body'] or o['path']
        cx, cy = o['x'] * CELL + CELL / 2, o['y'] * CELL + CELL / 2
        ang = o['b6'] * math.pi / 6
        ca, sa = math.cos(ang), math.sin(ang)
        gz = height(o['x'], o['y']) if True else 0
        if enemy:
            dyn.append((name, cx, gz, cy, o['b6'], len(o['path'])));
        nocull = 'RF_NOCULLING' in od.get('rflags', [])
        base = len(world.v); remap = {}
        band = bands[min(o['y'] // BAND_ROWS, len(bands) - 1)]
        for (a, b, c, ta, tb, tc) in mdl['T']:
            ids = []
            for vi, ti in ((a, ta), (b, tb), (c, tc)):
                key = (vi, ti)
                if key not in remap:
                    x, y, z = mdl['V'][vi]
                    rx, ry = x * ca - y * sa, x * sa + y * ca
                    nrm = mdl['N'][vi] if len(mdl['N']) == len(mdl['V']) else (0, 0, 1)
                    nx, ny = nrm[0] * ca - nrm[1] * sa, nrm[0] * sa + nrm[1] * ca
                    col = light((nx, ny, nrm[2]), nocull)
                    u, v = mdl['UV'][ti] if ti < len(mdl['UV']) else (0, 0)
                    remap[key] = world.vert(cx + rx, gz + z, cy + ry, u, 1 - v, 0, int(255 * sum(col) / 3))
                ids.append(remap[key])
            band.append((ids[0], ids[1], ids[2], tex, (1 if alpha else 0) | (16 if nocull else 0)))
    print('skipped (no model):', sorted(skipped.items())[:20])
    print('dynamic/enemy objects:', len(dyn))
    # ---- player helicopter (separate mesh)
    player = {}
    for part in ('p_apache', 'p_apache_vint', 'p_apache_vint_small', 'p_apache_kabina'):
        od = defs[part]; mp = od['model'].replace('\\', '/'); mdl = load_mdl(bank.path(mp))
        player[part] = (mdl, bank.get(model_skin(root, od, mdl, mp), MODEL_TEX, True))
    # ---- write
    b = bytearray(b'AWL1')
    b += struct.pack('<ii', W, H)
    b += struct.pack('<5f', *fog) + struct.pack('<3f', *sun_col) + struct.pack('<3f', *norm((sun_dir[0], sun_dir[2], sun_dir[1]))) + struct.pack('<3f', *amb)
    b += struct.pack('<f', water_info[0] if water_info else -1e9)
    b += struct.pack('<ff', hmin, hmax)
    b += bytes(cells[i * 4] for i in range(W * H))         # height bytes for gameplay queries
    b += struct.pack('<I', len(bank.blobs))
    for bl in bank.blobs: b += bl
    if len(b) % 2: b += b'\0'
    b += struct.pack('<I', len(world.v))
    for (x, y, z, u, v, col, lum) in world.v: b += struct.pack('<5fHBx', x, y, z, u, v, col, max(0, min(255, lum)))
    tris = []; bandtab = []
    for bl in bands:
        bandtab.append((len(tris), len(bl))); tris += bl
    b += struct.pack('<I', len(tris))
    for (x, y, z, t, f) in tris: b += struct.pack('<IIIhBx', x, y, z, t, f)
    b += struct.pack('<I', len(bandtab))
    for (f, n) in bandtab: b += struct.pack('<II', f, n)
    # player parts: verts in model space (converted to Y-up), tris, tex, tag offsets
    b += struct.pack('<I', len(player))
    for name, (mdl, tex) in player.items():
        tags = {k: v for k, v in mdl['tags'].items()}
        b += struct.pack('<32shI', name.encode(), tex, len(mdl['T']) * 3)
        for (a, bb, c, ta, tb, tc) in mdl['T']:
            for vi, ti in ((a, ta), (bb, tb), (c, tc)):
                x, y, z = mdl['V'][vi]; u, v = mdl['UV'][ti] if ti < len(mdl['UV']) else (0, 0)
                n = mdl['N'][vi] if len(mdl['N']) == len(mdl['V']) else (0, 0, 1)
                b += struct.pack('<8f', x, z, y, n[0], n[2], n[1], u, 1 - v)
        b += struct.pack('<I', len(tags))
        for k, v in tags.items(): b += struct.pack('<32s3f', k.encode()[:31], v[0], v[2], v[1])
    open(out, 'wb').write(b)
    print('verts %d tris %d textures %d bands %d -> %d bytes' % (len(world.v), len(tris), len(bank.blobs), len(bandtab), len(b)))

if __name__ == '__main__':
    main()

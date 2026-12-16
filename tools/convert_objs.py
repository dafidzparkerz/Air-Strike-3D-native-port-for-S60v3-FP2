# SPDX-License-Identifier: GPL-3.0-or-later
# Air Strike 3D native port for S60v3 FP2 - Copyright (C) 2026 dafidzparkerz
# This program is free software under the GNU GPL v3 or later; see LICENSE.
"""Build the dynamic-object pack for one mission: object definitions (objects/*.obj), weapons (*.wpn),
their models/sprites and the original RCSL scripts (copied verbatim, interpreted on device).

usage: convert_objs.py <extracted_dir> <mission_index> <out.awo>
Model vertices stay in the original Z-up space; the engine swaps axes when drawing.
"""
import sys, os, re, struct
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import convert, hmap, rcsl
from PIL import Image

FLAGS = {'FL_ONGROUND': 1, 'FL_ONGROUND_NORMAL': 2, 'FL_TEMPORARY': 4, 'FL_NODRAW': 8, 'FL_NONTARGET': 16,
         'FL_ONWATER': 32, 'FL_POINT_COLLISION': 64}
RFLAGS = {'RF_NOCULLING': 1, 'RF_NOLIGHTING': 2, 'RF_NODEPTHTEST': 4, 'RF_NODEPTHWRITE': 8, 'RF_BANNER': 16}
BLEND = {None: 0, 'BLEND_ALPHA': 1, 'BLEND_ADD': 2, 'BLEND_FILTER': 3}
TOUCH = {None: 0, 'TOUCH_PLAYER': 1, 'TOUCH_ENEMIES': 2}
TYPES = {None: 0, 'TYPE_SPRITE': 1, 'TYPE_MARK': 2, 'TYPE_HSPRITE': 3}

def parse_defs(root):
    out = {}
    for f in sorted(os.listdir(os.path.join(root, 'objects'))):
        for name, body in convert.parse_blocks(open(os.path.join(root, 'objects', f), encoding='latin1').read()):
            d = {'flags': 0, 'rflags': 0, 'attach': [], 'enemy': 0, 'player': 0}
            i = 0
            while i < len(body):
                t = body[i]; nxt = body[i + 1].strip('"') if i + 1 < len(body) else None
                if t in ('model', 'skin', 'script', 'blend', 'touch', 'type', 'shadow', 'sort', 'envmap', 'envmode'):
                    d[t] = nxt; i += 2; continue
                if t == 'frames':                          # sprite sheet: columns rows
                    d['frames'] = (int(float(body[i + 1])), int(float(body[i + 2]))); i += 3; continue
                if t in ('health', 'score', 'damage', 'light'):
                    try: d[t] = float(nxt)
                    except Exception: pass
                    i += 2; continue
                if t in ('min', 'max'):
                    d[t] = [float(x) for x in body[i + 1:i + 5]]; i += 5; continue
                if t == 'flag': d['flags'] |= FLAGS.get(nxt, 0); i += 2; continue
                if t == 'rflag': d['rflags'] |= RFLAGS.get(nxt, 0); i += 2; continue
                if t in ('enemy', 'player'): d[t] = 1; i += 1; continue
                if t == 'attach':
                    j = i + 1; mods = []
                    while body[j] in ('abs', 'night', 'id'):
                        if body[j] == 'id': mods.append(('id', body[j + 1].strip('"'))); j += 2
                        else: mods.append((body[j], None)); j += 1
                    obj = body[j].strip('"'); tag = body[j + 1].strip('"')
                    d['attach'].append((mods, obj, tag)); i = j + 2; continue
                i += 1
            out[name.lower()] = d
    return out

def parse_wpn(root):
    out = {}
    for f in sorted(os.listdir(os.path.join(root, 'weapons'))):
        for name, body in convert.parse_blocks(open(os.path.join(root, 'weapons', f), encoding='latin1').read()):
            w = {}
            for i, t in enumerate(body):
                if t in ('missile', 'flash') and i + 1 < len(body): w[t] = body[i + 1].strip('"').lower()
                if t == 'speed': w['speed'] = float(body[i + 1])
            out[name.lower()] = w
    return out

def parse_ps(root):
    """particle systems (particles/*.ps)"""
    out = {}
    for f in sorted(os.listdir(os.path.join(root, 'particles'))):
        for name, body in convert.parse_blocks(open(os.path.join(root, 'particles', f), encoding='latin1').read()):
            d = {'blend': 'BLEND_ALPHA', 'cols': 1, 'rows': 1, 'once': 0, 'rate': 10, 'life': 1, 'off': [0] * 6, 'isize': [1, 0],
                 'frame': [0, 0], 'color': [1, 1, 1, 1], 'vel': [0] * 6, 'dsize': 0, 'fade': 0, 'accel': [0, 0, 0], 'anim': 0,
                 'coords': 0, 'nodepth': 0, 'dmg': [0, 0, 0], 'draw': 0}
            i = 0
            def nums(k, n):
                return [float(x) for x in body[k:k + n]]
            while i < len(body):
                t = body[i]
                try:
                    if t == 'blend_mode': d['blend'] = body[i + 1]; i += 2; continue
                    if t == 'texture':
                        d['tex'] = body[i + 1].strip('"'); d['cols'] = int(body[i + 2]); d['rows'] = int(body[i + 3]); i += 4; continue
                    if t == 'emit_mode': d['once'] = 1 if body[i + 1] == 'EMIT_ONCE' else 0; i += 2; continue
                    if t == 'emit_rate': d['rate'] = float(body[i + 1]); i += 2; continue
                    if t == 'life_time': d['life'] = float(body[i + 1]); i += 2; continue
                    if t == 'init_offset': d['off'] = nums(i + 1, 6); i += 7; continue
                    if t == 'init_size': d['isize'] = nums(i + 1, 2); i += 3; continue
                    if t == 'init_frame': d['frame'] = nums(i + 1, 2); i += 3; continue
                    if t == 'init_color': d['color'] = nums(i + 1, 4); i += 5; continue
                    if t == 'init_velocity': d['vel'] = nums(i + 1, 6); i += 7; continue
                    if t == 'size': d['dsize'] = float(body[i + 1]); i += 2; continue
                    if t == 'fade_factor': d['fade'] = float(body[i + 1]); i += 2; continue
                    if t == 'accel': d['accel'] = nums(i + 1, 3); i += 4; continue
                    if t == 'anim_mode': d['anim'] = 1; i += 2; continue
                    if t == 'coords': d['coords'] = 1 if body[i + 1] == 'COORD_CILINDER' else 2; i += 2; continue
                    if t == 'rflag': d['nodepth'] |= body[i + 1] == 'RF_NODEPTHTEST'; i += 2; continue
                    if t == 'draw_mode': d['draw'] = 1 if body[i + 1] == 'DRAW_HORIZ' else 2; i += 2; continue
                    if t == 'damage': d['dmg'] = [TOUCH.get(body[i + 1], 0)] + nums(i + 2, 2); i += 5; continue
                except (ValueError, IndexError):
                    pass
                i += 1
            out[name.lower()] = d
    return out

def ps_texture(bank, ps):
    """additive particles: premultiply by alpha (no alpha channel needed); alpha particles keep 8-bit alpha"""
    if 'tex' not in ps: return -1
    full = bank.path(ps['tex'])
    if not full: print('  missing texture', ps['tex']); return -1
    im = Image.open(full).convert('RGBA')
    lim = 64 if ps['cols'] * ps['rows'] == 1 else 128
    w = min(lim, 1 << (im.width.bit_length() - 1)); h = min(lim, 1 << (im.height.bit_length() - 1))
    im = im.resize((w, h), Image.LANCZOS)
    add = ps['blend'] == 'BLEND_ADD'
    if add:
        px = [(r * a // 255, g * a // 255, b * a // 255, 255) for (r, g, b, a) in im.getdata()]
        im = Image.new('RGBA', im.size); im.putdata(px)
    return bank.add_image(ps['tex'].lower().replace('\\', '/') + ('#padd' if add else '#palpha'), im, not add)

def main():
    root, idx, outp = sys.argv[1], int(sys.argv[2]), sys.argv[3]
    mission = convert.load_missions(root)[idx]
    m = hmap.load(os.path.join(root, mission['map'][0].replace('\\', '/')))
    defs = parse_defs(root); wpns = parse_wpn(root); pss = parse_ps(root)
    # every particle system becomes a synthetic invisible object carrying one emitter (attach / create both work)
    for k, ps in pss.items():
        if k not in defs:
            defs[k] = {'flags': FLAGS['FL_NODRAW'] | FLAGS['FL_TEMPORARY'], 'rflags': 0, 'attach': [], 'enemy': 0, 'player': 0, 'ps': k}
    bank = convert.Bank(root)
    need, wneed, scripts = [], [], []
    def want(name):
        name = name.lower()
        if name in defs and name not in need:
            need.append(name)
            d = defs[name]
            for (_, obj, _) in d['attach']: want(obj)
            if 'script' in d: want_script(d['script'])
        elif name in wpns and name not in wneed:
            wneed.append(name)
            for k in ('missile', 'flash'):
                if k in wpns[name]: want(wpns[name][k])
    def want_script(path):
        path = path.replace('\\', '/').lower()
        if path in scripts: return
        scripts.append(path)
        full = bank.path(path)
        if not full: print('  missing script', path); return
        s = rcsl.load(full)
        for st in s['strg'].split(b'\0'):
            if st: want(st.decode('latin1'))
    for o in m['objs']:
        want(str(o['model']))
        if o['item']: want(o['item'])
        if o['script']: want(o['script'])
    want_script('scripts/player/player_a.scr')
    for n in ('p_apache', 'p_expl1', 'p_expl_wave', 'score_num'):
        want(n)
    for w in list(wpns):
        if w.startswith('p_wpn'): want(w)
    print('defs %d weapons %d scripts %d' % (len(need), len(wneed), len(scripts)))
    # models
    models, mkeys = [], {}
    def model_for(d):
        if 'model' not in d: return -1
        mp = d['model'].replace('\\', '/'); full = bank.path(mp)
        if not full: print('  missing model', mp); return -1
        mdl = convert.load_mdl(full)
        alpha = d.get('blend') in ('BLEND_ALPHA',)
        tex = bank.get(convert.model_skin(root, d, mdl, mp), convert.MODEL_TEX, alpha)
        key = (mp.lower(), tex)
        if key in mkeys: return mkeys[key]
        mkeys[key] = len(models); models.append((mdl, tex)); return mkeys[key]
    def sprite_tex(d):
        if 'skin' not in d: return -1
        return bank.get(d['skin'], 32, True)
    b = bytearray(b'AWO1')
    recs = []
    for n in need:
        d = defs[n]
        mi = model_for(d)
        st = sprite_tex(d) if d.get('type') else -1
        si = scripts.index(d['script'].replace('\\', '/').lower()) if 'script' in d else -1
        recs.append((n, d, mi, st, si))
        if 'ps' in d:                     # particle textures must be in the bank before it is written
            ps = pss[d['ps']]
            ps['ti'] = ps_texture(bank, ps)
    # textures
    b += struct.pack('<I', len(bank.blobs))
    for bl in bank.blobs:
        b += bl
        if len(b) % 2: b += b'\0'
    if len(b) % 4: b += b'\0' * (4 - len(b) % 4)
    # models
    b += struct.pack('<I', len(models))
    for (mdl, tex) in models:
        tris = mdl['T']
        b += struct.pack('<hHI', tex, 0, len(tris) * 3)
        xs = [v for v in mdl['V']]
        for (a, bb, c, ta, tb, tc) in tris:
            for vi, ti in ((a, ta), (bb, tb), (c, tc)):
                x, y, z = mdl['V'][vi]; nrm = mdl['N'][vi]
                u, v = mdl['UV'][ti] if ti < len(mdl['UV']) else (0, 0)
                b += struct.pack('<8f', x, y, z, nrm[0], nrm[1], nrm[2], u, 1 - v)
        rad = max((x * x + y * y + z * z) ** 0.5 for (x, y, z) in mdl['V']) if mdl['V'] else 0
        b += struct.pack('<fI', rad, len(mdl['tags']))
        for k, v in mdl['tags'].items(): b += struct.pack('<32s6f', k.encode()[:31], *v)
    # object definitions
    b += struct.pack('<I', len(recs))
    for (n, d, mi, st, si) in recs:
        b += struct.pack('<32shhhBBBBBBH', n.encode()[:31], mi, st, si, d['flags'], d['rflags'], BLEND.get(d.get('blend'), 0),
                         TOUCH.get(d.get('touch'), 0), TYPES.get(d.get('type'), 0), d['enemy'] | (d['player'] << 1), len(d['attach']))
        mn = d.get('min', [0, 0, 0, 0]); mx = d.get('max', [0, 0, 0, 0])
        b += struct.pack('<4f8f', d.get('health', 0), d.get('score', 0), d.get('damage', 0), d.get('light', 0), *(mn + mx))
        for (mods, obj, tag) in d['attach']:
            fl = 0; ident = ''
            for (k, v) in mods:
                if k == 'abs': fl |= 1
                if k == 'night': fl |= 2
                if k == 'id': fl |= 4; ident = v
            oi = need.index(obj.lower()) if obj.lower() in need else -1
            b += struct.pack('<hH32s32s', oi, fl, ident.encode()[:31], tag.encode()[:31])
    # weapons
    b += struct.pack('<I', len(wneed))
    for n in wneed:
        w = wpns[n]
        mi = need.index(w['missile']) if w.get('missile') in need else -1
        fi = need.index(w['flash']) if w.get('flash') in need else -1
        b += struct.pack('<32shhf', n.encode()[:31], mi, fi, w.get('speed', 0))
    # scripts (raw RCSL)
    b += struct.pack('<I', len(scripts))
    for p in scripts:
        full = bank.path(p); data = open(full, 'rb').read() if full else b''
        b += struct.pack('<64sI', p.encode()[:63], len(data)) + data
        while len(b) % 4: b += b'\0'
    # map object instances that are dynamic (have a script) -> spawned at level start
    inst = []
    for o in m['objs']:
        n = str(o['model']).lower()
        if n in need and 'script' in defs[n]:
            inst.append((need.index(n), o))
    b += struct.pack('<I', len(inst))
    for (di, o) in inst:
        item = need.index(o['item'].lower()) if o['item'] and o['item'].lower() in need else -1
        b += struct.pack('<hhffffI', di, item, o['x'] * 40.0 + 20, o['y'] * 40.0 + 20, o['b6'] * 30.0, 0, len(o['path']))
        for p in o['path']:
            b += struct.pack('<8f', p[0] * 40.0 + 20, p[1] * 40.0 + 20, *[x * 40.0 + 20 for x in p[3:7]], p[2], p[7])
    # particle systems: 'PSYS' count, then per synthetic def index: record
    psl = [(need.index(n), defs[n]['ps']) for n in need if 'ps' in defs[n]]
    b += b'PSYS' + struct.pack('<I', len(psl))
    for (di, k) in psl:
        d = pss[k]
        ti = d.get('ti', -1)
        b += struct.pack('<hhBBBBBBBB', di, ti, d['cols'], d['rows'], BLEND.get(d['blend'], 1), d['once'], d['anim'], d['coords'], d['nodepth'], int(d['dmg'][0]))
        b += struct.pack('<27f', d['rate'], d['life'], *d['off'], *d['isize'], *d['frame'], *d['color'], *d['vel'], d['dsize'], d['fade'], *d['accel'])
        b += struct.pack('<2f', d['dmg'][1], d['dmg'][2])
    # sprite sheets: 'FRMS' count, then (def index, cols, rows); the frame number is entity field 33
    fl = [(need.index(n), defs[n]['frames']) for n in need if isinstance(defs[n].get('frames'), tuple)]
    b += b'FRMS' + struct.pack('<I', len(fl))
    for (di, (c, r)) in fl: b += struct.pack('<hBB', di, c, r)
    open(outp, 'wb').write(b)
    print('particle systems %d, sprite sheets %d' % (len(psl), len(fl)))
    print('models %d textures %d dynamic instances %d -> %d bytes' % (len(models), len(bank.blobs), len(inst), len(b)))
    return [n for n in need]

if __name__ == '__main__':
    main()

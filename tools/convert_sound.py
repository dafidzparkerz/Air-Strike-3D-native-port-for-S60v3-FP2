# SPDX-License-Identifier: GPL-3.0-or-later
# Air Strike 3D native port for S60v3 FP2 - Copyright (C) 2026 dafidzparkerz
# This program is free software under the GNU GPL v3 or later; see LICENSE.
"""Sound data for the E72 port.

  data/sfx.dat      "AWSF" u32 count, then per sample: char name[32] (lower case, '/' separators),
                    u32 nsamples, s16 mono PCM at 22050 Hz
  data/trackNN.adp  "AWAD" u32 rate, u32 nsamples, u32 nblocks, then IMA ADPCM blocks of
                    BLK samples: s16 first sample, u8 step index, u8 pad, (BLK-1)/2 bytes of nibbles
                    (low nibble first); rendered from the original .mo3 modules with libopenmpt
  data/music.txt    line 0 = menu track, line n = track of mission n (from maps/levels.txt)

usage: convert_sound.py <extracted-root> <data-dir>
"""
import ctypes, glob, os, struct, sys, wave
import numpy as np

RATE = 22050
BLK = 2049                     # 1 + 2048 nibbles -> 1028-byte blocks

STEP = [7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107,
        118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
        1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894,
        6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767]
IDX = [-1, -1, -1, -1, 2, 4, 6, 8]


def read_wav(path):
    w = wave.open(path)
    n, ch, sw, rate = w.getnframes(), w.getnchannels(), w.getsampwidth(), w.getframerate()
    raw = w.readframes(n)
    a = (np.frombuffer(raw, np.uint8).astype(np.int32) - 128) * 256 if sw == 1 else np.frombuffer(raw, '<i2').astype(np.int32)
    if ch == 2: a = (a[0::2] + a[1::2]) // 2
    if rate != RATE:                                       # linear resample (11025 -> 22050)
        x = np.arange(int(len(a) * RATE / rate)) * (rate / RATE)
        a = np.interp(x, np.arange(len(a)), a)
    return np.clip(a, -32768, 32767).astype('<i2')


def adpcm_encode(pcm):
    out = bytearray(); nb = 0
    for b0 in range(0, len(pcm), BLK):
        blk = pcm[b0:b0 + BLK]
        if len(blk) < BLK: blk = np.concatenate([blk, np.zeros(BLK - len(blk), np.int16)])
        pred = int(blk[0]); idx = 0
        if b0:                                             # keep the step size of the previous block
            idx = last_idx
        out += struct.pack('<hBB', pred, idx, 0)
        nib = []
        for s in blk[1:]:
            step = STEP[idx]; d = int(s) - pred; code = 0
            if d < 0: code = 8; d = -d
            diff = step >> 3
            if d >= step: code |= 4; d -= step; diff += step
            if d >= step >> 1: code |= 2; d -= step >> 1; diff += step >> 1
            if d >= step >> 2: code |= 1; diff += step >> 2
            pred = max(-32768, min(32767, pred - diff if code & 8 else pred + diff))
            idx = max(0, min(88, idx + IDX[code & 7]))
            nib.append(code)
        last_idx = idx
        out += bytes(nib[k] | (nib[k + 1] << 4) for k in range(0, len(nib), 2))
        nb += 1
    return out, nb


def render_mo3(path):
    L = ctypes.CDLL('libopenmpt.so.0')
    L.openmpt_module_create_from_memory2.restype = ctypes.c_void_p
    L.openmpt_module_create_from_memory2.argtypes = [ctypes.c_char_p, ctypes.c_size_t] + [ctypes.c_void_p] * 7
    L.openmpt_module_read_mono.restype = ctypes.c_size_t
    L.openmpt_module_read_mono.argtypes = [ctypes.c_void_p, ctypes.c_int32, ctypes.c_size_t, ctypes.c_void_p]
    L.openmpt_module_destroy.argtypes = [ctypes.c_void_p]
    d = open(path, 'rb').read()
    m = L.openmpt_module_create_from_memory2(d, len(d), None, None, None, None, None, None, None)
    if not m: raise RuntimeError('openmpt cannot load ' + path)
    chunks = []; buf = (ctypes.c_int16 * 8192)()
    while True:
        n = L.openmpt_module_read_mono(m, RATE, 8192, buf)
        if n == 0: break
        chunks.append(np.frombuffer(bytes(buf)[:n * 2], '<i2').copy())
    L.openmpt_module_destroy(m)
    return np.concatenate(chunks)


def main():
    root, out = sys.argv[1], sys.argv[2]
    sys.path.insert(0, os.path.dirname(__file__))
    import convert
    # --- sfx
    files = sorted(glob.glob(os.path.join(root, 'sounds', '*.wav')))
    b = bytearray(b'AWSF' + struct.pack('<I', len(files)))
    for f in files:
        name = ('sounds/' + os.path.basename(f)).lower().encode()
        pcm = read_wav(f)
        b += name.ljust(32, b'\0') + struct.pack('<I', len(pcm)) + pcm.tobytes()
    open(os.path.join(out, 'sfx.dat'), 'wb').write(b)
    print('sfx.dat', len(files), 'samples', len(b), 'bytes')
    # --- music
    ms = convert.load_missions(root)
    tracks = [m['music'][0].replace('\\', '/') for m in ms]
    menu = tracks[20] if len(tracks) > 20 else tracks[0]        # entries after the 20 missions = intro/menu maps
    lines = [menu] + tracks[:20]
    for t in sorted(set(lines)):
        dst = os.path.join(out, os.path.basename(t).replace('.mo3', '.adp'))
        if not os.path.exists(dst):
            pcm = render_mo3(os.path.join(root, t))
            peak = max(1, int(np.abs(pcm.astype(np.int32)).max()))
            pcm = (pcm.astype(np.int32) * min(4.0, 30000.0 / peak)).astype(np.int16)   # normalise
            data, nb = adpcm_encode(pcm)
            open(dst, 'wb').write(b'AWAD' + struct.pack('<III', RATE, len(pcm), nb) + data)
            print(dst, '%.1f s' % (len(pcm) / RATE), len(data), 'bytes')
    open(os.path.join(out, 'music.txt'), 'w').write(''.join(os.path.basename(t).replace('.mo3', '.adp') + '\n' for t in lines))


if __name__ == '__main__':
    main()

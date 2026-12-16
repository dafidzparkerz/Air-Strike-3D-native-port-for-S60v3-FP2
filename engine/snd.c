/* SPDX-License-Identifier: GPL-3.0-or-later
   Air Strike 3D native port for S60v3 FP2 - Copyright (C) 2026 dafidzparkerz
   This program is free software under the GNU GPL v3 or later; see LICENSE. */
/* Software mixer. The host calls snd_mix() from its audio callback (same thread as the game on
   both the PC host and Symbian, so no locking). Music is IMA ADPCM decoded on the fly. */
#include "snd.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NVOICE 10

typedef struct { char name[32]; s16 *pcm; int n; } Sample;
typedef struct { int id, pos, loop, lv, rv, gen; u32 start; } Voice;

static Sample *g_smp; static int g_nsmp;
static Voice g_v[NVOICE];
static int g_gen = 1;
static u32 g_clock;                          /* samples mixed so far */
static char g_dir[256];
int g_snd_sfxvol = 8, g_snd_musvol = 6;

/* music */
static u8 *g_mus; static int g_mus_size, g_mus_blocks, g_mus_blk, g_mus_nib, g_mus_pred, g_mus_idx;
static char g_mus_name[32];
#define BLK 2049
#define BLKBYTES (4 + (BLK - 1) / 2)

static const short k_step[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107,
    118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
    1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894,
    6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767 };
static const signed char k_idx[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };

static u32 rd32(const u8 *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((u32)p[3] << 24); }

int snd_init(const char *datadir)
{
    char p[300]; size_t sz; u8 *d; int i, off = 8;
    strncpy(g_dir, datadir, 255);
    sprintf(p, "%s/sfx.dat", datadir);
    d = (u8 *)hb_readfile(p, &sz);
    if (!d || sz < 8 || memcmp(d, "AWSF", 4)) { free(d); return -1; }
    g_nsmp = (int)rd32(d + 4);
    g_smp = (Sample *)calloc(g_nsmp, sizeof(Sample));
    for (i = 0; i < g_nsmp && off + 36 <= (int)sz; i++) {
        memcpy(g_smp[i].name, d + off, 31); off += 32;
        g_smp[i].n = (int)rd32(d + off); off += 4;
        g_smp[i].pcm = (s16 *)malloc(g_smp[i].n * 2 + 2);
        memcpy(g_smp[i].pcm, d + off, g_smp[i].n * 2); off += g_smp[i].n * 2;
    }
    free(d);
    return 0;
}

int snd_find(const char *name)
{
    char n[32]; int i;
    for (i = 0; i < 31 && name[i]; i++) { char c = name[i]; n[i] = c == '\\' ? '/' : (c >= 'A' && c <= 'Z') ? c + 32 : c; }
    n[i] = 0;
    for (i = 0; i < g_nsmp; i++) if (!strcmp(g_smp[i].name, n)) return i;
    return -1;
}

static void levels(Voice *v, int vol, int pan)
{
    int k = g_snd_sfxvol * 26;                           /* 0..260 */
    if (pan < -256) pan = -256; if (pan > 256) pan = 256;
    if (vol > 256) vol = 256; if (vol < 0) vol = 0;
    vol = vol * k >> 8;
    v->lv = vol * (pan > 0 ? 256 - pan : 256) >> 8;
    v->rv = vol * (pan < 0 ? 256 + pan : 256) >> 8;
}

int snd_play(int id, int vol, int pan, int loop)
{
    int i, best = -1, same = 0, oldest_same = -1; u32 bestage = 0;
    if (id < 0 || id >= g_nsmp || g_snd_sfxvol == 0 || vol <= 8) return -1;
    for (i = 0; i < NVOICE; i++) {
        Voice *v = &g_v[i];
        if (v->id < 0 || !v->gen) continue;
        if (v->id == id && !v->loop) {
            if (g_clock - v->start < SND_RATE / 25) return -1;    /* same sound retriggered within 40 ms */
            same++;
            if (oldest_same < 0 || v->start < g_v[oldest_same].start) oldest_same = i;
        }
    }
    if (same >= 2) best = oldest_same;                           /* at most 2 copies of one sound (autofire) */
    else for (i = 0; i < NVOICE; i++) {
        Voice *v = &g_v[i];
        if (!v->gen) { best = i; break; }
        if (!v->loop && g_clock - v->start >= bestage) { bestage = g_clock - v->start; best = i; }
    }
    if (best < 0) return -1;
#ifndef __SYMBIAN32__
    if (getenv("AS_SNDLOG")) printf("SND %s vol %d pan %d%s\n", g_smp[id].name, vol, pan, loop ? " loop" : "");
#endif
    {
        Voice *v = &g_v[best];
        v->id = id; v->pos = 0; v->loop = loop; v->start = g_clock;
        v->gen = g_gen = (g_gen + 1) & 0x7fff; if (!v->gen) v->gen = g_gen = 1;
        levels(v, vol, pan);
        return best | (v->gen << 8);
    }
}

static Voice *voice(int h)
{
    Voice *v;
    if (h < 0) return 0;
    v = &g_v[h & 0xff];
    return (h & 0xff) < NVOICE && v->gen == (h >> 8) ? v : 0;
}
void snd_set(int h, int vol, int pan) { Voice *v = voice(h); if (v) levels(v, vol, pan); }
void snd_stop(int h) { Voice *v = voice(h); if (v) v->gen = 0; }
void snd_stop_all(void) { int i; for (i = 0; i < NVOICE; i++) g_v[i].gen = 0; }
void snd_volume(int sfx, int music) { g_snd_sfxvol = sfx; g_snd_musvol = music; if (!sfx) snd_stop_all(); }

void snd_music(const char *file)
{
    char p[300]; size_t sz;
    if (file && g_mus && !strcmp(file, g_mus_name)) return;
    free(g_mus); g_mus = 0; g_mus_name[0] = 0;
    if (!file || !file[0]) return;
    sprintf(p, "%s/%s", g_dir, file);
    g_mus = (u8 *)hb_readfile(p, &sz);
    if (!g_mus || sz < 16 || memcmp(g_mus, "AWAD", 4)) { free(g_mus); g_mus = 0; return; }
    g_mus_size = (int)sz;
    g_mus_blocks = (int)rd32(g_mus + 12);
    if (16 + (long)g_mus_blocks * BLKBYTES > (long)sz) g_mus_blocks = (int)((sz - 16) / BLKBYTES);
    g_mus_blk = -1; g_mus_nib = BLK;
    strncpy(g_mus_name, file, 31);
}

static int music_sample(void)
{
    const u8 *b; int code, step, diff;
    if (g_mus_nib >= BLK) {                              /* next block (wraps: music loops) */
        if (++g_mus_blk >= g_mus_blocks) g_mus_blk = 0;
        b = g_mus + 16 + g_mus_blk * BLKBYTES;
        g_mus_pred = (s16)(b[0] | (b[1] << 8)); g_mus_idx = b[2] > 88 ? 88 : b[2];
        g_mus_nib = 1;
        return g_mus_pred;
    }
    b = g_mus + 16 + g_mus_blk * BLKBYTES + 4 + ((g_mus_nib - 1) >> 1);
    code = (g_mus_nib - 1) & 1 ? *b >> 4 : *b & 15;
    g_mus_nib++;
    step = k_step[g_mus_idx];
    diff = step >> 3;
    if (code & 4) diff += step;
    if (code & 2) diff += step >> 1;
    if (code & 1) diff += step >> 2;
    g_mus_pred += code & 8 ? -diff : diff;
    if (g_mus_pred > 32767) g_mus_pred = 32767; else if (g_mus_pred < -32768) g_mus_pred = -32768;
    g_mus_idx += k_idx[code & 7];
    if (g_mus_idx < 0) g_mus_idx = 0; else if (g_mus_idx > 88) g_mus_idx = 88;
    return g_mus_pred;
}

#define MIXCHUNK 256
void snd_mix(s16 *out, int frames)
{
    static int acc[MIXCHUNK * 2];
    while (frames > 0) {
        int n = frames > MIXCHUNK ? MIXCHUNK : frames, i, k;
        if (g_mus && g_snd_musvol) {
            int mv = g_snd_musvol * 20;                  /* 0..200 of 256 */
            for (i = 0; i < n; i++) { int s = music_sample() * mv >> 8; acc[2 * i] = s; acc[2 * i + 1] = s; }
        } else memset(acc, 0, n * 2 * sizeof(int));
        for (k = 0; k < NVOICE; k++) {
            Voice *v = &g_v[k]; const Sample *sm; int lv, rv, pos, len;
            if (!v->gen) continue;
            sm = &g_smp[v->id]; lv = v->lv; rv = v->rv; pos = v->pos; len = sm->n;
            for (i = 0; i < n; i++) {
                int s;
                if (pos >= len) { if (!v->loop) { v->gen = 0; break; } pos = 0; }
                s = sm->pcm[pos++];
                acc[2 * i] += s * lv >> 8; acc[2 * i + 1] += s * rv >> 8;
            }
            v->pos = pos;
        }
        for (i = 0; i < n * 2; i++) { int s = acc[i]; out[i] = (s16)(s > 32767 ? 32767 : s < -32768 ? -32768 : s); }
        out += n * 2; frames -= n; g_clock += n;
    }
}

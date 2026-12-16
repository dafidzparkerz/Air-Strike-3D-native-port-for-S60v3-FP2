/* SPDX-License-Identifier: GPL-3.0-or-later
   Air Strike 3D native port for S60v3 FP2 - Copyright (C) 2026 dafidzparkerz
   This program is free software under the GNU GPL v3 or later; see LICENSE. */
/* 2D screens: splash, menu, captions (data/ui.dat from tools/convert_ui.py) */
#include "aw.h"
#include "ui.h"
#include <string.h>
#include <stdlib.h>

static UiImage g_img[48]; static int g_nimg;
static u16 *g_ufb; static int g_upitch;

int ui_load(const char *path)
{
    size_t sz; u8 *d = (u8 *)hb_readfile(path, &sz), *p;
    u32 n, i;
    if (!d || sz < 8 || memcmp(d, "AWUI", 4)) { free(d); return -1; }
    memcpy(&n, d + 4, 4); p = d + 8;
    for (i = 0; i < n && g_nimg < 48; i++) {
        UiImage *m = &g_img[g_nimg++];
        u16 w, h;
        memcpy(m->name, p, 16); m->name[15] = 0; p += 16;
        memcpy(&w, p, 2); memcpy(&h, p + 2, 2); p += 4;
        m->w = w; m->h = h;
        m->pix = (u16 *)malloc(w * h * 2); memcpy(m->pix, p, w * h * 2); p += w * h * 2;
        m->a = (u8 *)malloc(w * h); memcpy(m->a, p, w * h); p += w * h;
    }
    free(d);
    return 0;
}

const UiImage *ui_get(const char *name)
{
    int i;
    for (i = 0; i < g_nimg; i++) if (!strcmp(g_img[i].name, name)) return &g_img[i];
    return 0;
}

void ui_target(u16 *fb, int pitch) { g_ufb = fb; g_upitch = pitch; }

#define EXM 0x07E0F81Fu
#define EX(c) ((((u32)(c)) | ((u32)(c) << 16)) & EXM)
#define UNEX(e) ((u16)((e) | ((e) >> 16)))

/* mode UI_ALPHA: alpha blend scaled by k/32; UI_ADD: additive scaled by k/32 */
void ui_blit(const UiImage *m, int x, int y, int mode, int k)
{
    int i, j;
    if (!m || k <= 0) return;
    if (k > 32) k = 32;
    for (j = 0; j < m->h; j++) {
        int sy = y + j; u16 *dst; const u16 *src; const u8 *al;
        if (sy < 0 || sy >= SCR_H) continue;
        dst = g_ufb + sy * g_upitch; src = m->pix + j * m->w; al = m->a + j * m->w;
        for (i = 0; i < m->w; i++) {
            int sx = x + i; u32 e, d;
            if (sx < 0 || sx >= SCR_W) continue;
            e = EX(src[i]);
            if (mode == UI_ADD) {
                u32 s, o;
                if (k < 32) e = ((e * k) >> 5) & EXM;
                s = e + EX(dst[sx]); o = s & 0x08010020u;
                s = (s | (o - (o >> 5)) | ((o >> 6) & 0x00200000u)) & EXM;
                dst[sx] = UNEX(s);
            } else {
                int a = (al[i] * k + 128) >> 8;           /* 0..32 */
                if (a <= 0) continue;
                if (a >= 32) { dst[sx] = src[i]; continue; }
                d = EX(dst[sx]);
                dst[sx] = UNEX(((e * a + d * (32 - a)) >> 5) & EXM);
            }
        }
    }
}

void ui_blit_center(const UiImage *m, int y, int mode, int k) { if (m) ui_blit(m, (SCR_W - m->w) / 2, y, mode, k); }

/* scale the whole screen towards black: k/32 */
void ui_darken(int k)
{
    int x, y;
    for (y = 0; y < SCR_H; y++) {
        u16 *r = g_ufb + y * g_upitch;
        for (x = 0; x < SCR_W; x++) r[x] = UNEX(((EX(r[x]) * k) >> 5) & EXM);
    }
}

void ui_fill(int x0, int y0, int w, int h, u16 c)
{
    int x, y;
    for (y = y0; y < y0 + h; y++) {
        if (y < 0 || y >= SCR_H) continue;
        for (x = x0; x < x0 + w; x++) if (x >= 0 && x < SCR_W) g_ufb[y * g_upitch + x] = c;
    }
}

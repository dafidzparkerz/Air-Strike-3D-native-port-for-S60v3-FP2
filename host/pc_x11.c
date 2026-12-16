/* SPDX-License-Identifier: GPL-3.0-or-later
   Air Strike 3D native port for S60v3 FP2 - Copyright (C) 2026 dafidzparkerz
   This program is free software under the GNU GPL v3 or later; see LICENSE. */
/* PC test host: X11 window (libX11 loaded without headers), 2x scale.
   Keys: arrows = roll, space = camera turn, Esc = quit.
   Headless:  pc_x11 <datadir> --script <keys-per-frame file> <out-prefix>  (renders PPM frames) */
#include "../engine/aw.h"
#include "../engine/snd.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <dlfcn.h>

void *hb_readfile(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb"); long n; void *d;
    if (!f) return 0;
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    d = malloc(n);
    if (fread(d, 1, n, f) != (size_t)n) { fclose(f); free(d); return 0; }
    fclose(f); *size = n; return d;
}

static u16 fb[SCR_W * SCR_H];

static void save_ppm(const char *fn)
{
    FILE *f = fopen(fn, "wb"); int i;
    fprintf(f, "P6\n%d %d\n255\n", SCR_W, SCR_H);
    for (i = 0; i < SCR_W * SCR_H; i++) {
        u16 c = fb[i]; unsigned char p[3];
        p[0] = ((c >> 11) & 31) * 255 / 31; p[1] = ((c >> 5) & 63) * 255 / 63; p[2] = (c & 31) * 255 / 31;
        fwrite(p, 1, 3, f);
    }
    fclose(f);
}

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
double hb_now(void) { return now(); }

/* ---- minimal Xlib ABI ---- */
typedef void Display; typedef unsigned long Window; typedef void Visual; typedef void *GC; typedef void XImage;
typedef union { int type; long pad[24]; } XEvent;
#define KeyPress 2
#define KeyRelease 3
#define KeyPressMask (1L << 0)
#define KeyReleaseMask (1L << 1)
#define ZPixmap 2

int main(int argc, char **argv)
{
    const char *data = argc > 1 ? argv[1] : "data";
    int r = game_init(data);
    if (r) { printf("game_init failed %d\n", r); return 1; }

    if (argc > 4 && !strcmp(argv[2], "--script")) {
        /* each line: <frames> <keys-bitmask> ; renders a frame every 4 ticks (25 fps) */
        FILE *f = fopen(argv[3], "r"); int n, k, frame = 0, i; char fn[512]; double t0, tr = 0;
        FILE *wav = getenv("AS_WAV") ? fopen(getenv("AS_WAV"), "wb") : 0; long wavn = 0; double wacc = 0;
        if (wav) fwrite(fn, 1, 44, wav);                  /* header written at the end */
        if (!getenv("AS_MENU")) game_start();
        while (fscanf(f, "%d %d", &n, &k) == 2) {
            for (i = 0; i < n; i++) {
                int j;
                if (getenv("AS_DT")) game_step(k, (float)atof(getenv("AS_DT")));
                if (wav) {                                 /* audio as the device would mix it */
                    static s16 ab[4096 * 2]; int na;
                    wacc += (getenv("AS_DT") ? atof(getenv("AS_DT")) : 0.04) * SND_RATE; na = (int)wacc; wacc -= na;
                    if (na > 4096) na = 4096;
                    snd_mix(ab, na); fwrite(ab, 4, na, wav); wavn += na;
                }
                else for (j = 0; j < 4; j++) game_tick(k);
                t0 = now(); game_render(fb, SCR_W); tr += now() - t0;
                if (frame % 10 == 0) { char dbg[24000]; extern void game_debug(char *); game_debug(dbg); printf("%4d %s\n", frame, dbg); }
                if (frame % 5 == 0) { sprintf(fn, "%s%04d.ppm", argv[4], frame); save_ppm(fn); }
                frame++;
            }
        }
#ifdef RSTAT
        { extern long st_tri, st_line, st_span, st_px, st_fast, st_gour; {extern long st_cat[8]; int q; for(q=0;q<8;q++) printf("cat%d %ld ",q,st_cat[q]/frame);} printf("per frame: tri %ld line %ld span %ld px %ld fast %ld gour %ld\n", st_tri/frame, st_line/frame, st_span/frame, st_px/frame, st_fast/frame, st_gour/frame); }
#endif
        if (wav) {
            unsigned char h[44]; long db = wavn * 4;
            memcpy(h, "RIFF", 4); h[4] = (db + 36) & 255; h[5] = (db + 36) >> 8 & 255; h[6] = (db + 36) >> 16 & 255; h[7] = (db + 36) >> 24 & 255;
            memcpy(h + 8, "WAVEfmt ", 8); h[16] = 16; h[17] = h[18] = h[19] = 0; h[20] = 1; h[21] = 0; h[22] = 2; h[23] = 0;
            h[24] = SND_RATE & 255; h[25] = SND_RATE >> 8; h[26] = h[27] = 0;
            h[28] = (SND_RATE * 4) & 255; h[29] = (SND_RATE * 4) >> 8 & 255; h[30] = (SND_RATE * 4) >> 16; h[31] = 0;
            h[32] = 4; h[33] = 0; h[34] = 16; h[35] = 0; memcpy(h + 36, "data", 4);
            h[40] = db & 255; h[41] = db >> 8 & 255; h[42] = db >> 16 & 255; h[43] = db >> 24 & 255;
            fseek(wav, 0, SEEK_SET); fwrite(h, 1, 44, wav); fclose(wav);
        }
        { extern double g_prof[8]; printf("frames %d, avg render %.2f ms (x86) | update %.2f clear %.2f world %.2f ents %.2f ms\n", frame, tr * 1000 / frame, g_prof[0]*1000/frame, g_prof[1]*1000/frame, g_prof[2]*1000/frame, g_prof[3]*1000/frame); }
        return 0;
    }
    {
        void *x = dlopen("libX11.so.6", RTLD_NOW);
        Display *(*XOpenDisplay)(const char *); int (*XDefaultScreen)(Display *); Window (*XRootWindow)(Display *, int);
        Window (*XCreateSimpleWindow)(Display *, Window, int, int, unsigned, unsigned, unsigned, unsigned long, unsigned long);
        int (*XSelectInput)(Display *, Window, long); int (*XMapWindow)(Display *, Window);
        Visual *(*XDefaultVisual)(Display *, int); int (*XDefaultDepth)(Display *, int); GC (*XDefaultGC)(Display *, int);
        XImage *(*XCreateImage)(Display *, Visual *, unsigned, int, int, char *, unsigned, unsigned, int, int);
        int (*XPutImage)(Display *, Window, GC, XImage *, int, int, int, int, unsigned, unsigned);
        int (*XPending)(Display *); int (*XNextEvent)(Display *, XEvent *); unsigned long (*XLookupKeysym)(void *, int);
        int (*XFlush)(Display *); int (*XStoreName)(Display *, Window, const char *);
        Display *d; Window w; int scr, keys = 0, running = 1; XImage *img; unsigned *pix;
        double acc = 0, last;
        if (!x) { printf("no libX11\n"); return 1; }
#define L(n) *(void **)&n = dlsym(x, #n)
        L(XOpenDisplay); L(XDefaultScreen); L(XRootWindow); L(XCreateSimpleWindow); L(XSelectInput); L(XMapWindow);
        L(XDefaultVisual); L(XDefaultDepth); L(XDefaultGC); L(XCreateImage); L(XPutImage); L(XPending); L(XNextEvent);
        L(XLookupKeysym); L(XFlush); L(XStoreName);
        d = XOpenDisplay(0); if (!d) { printf("cannot open display\n"); return 1; }
        scr = XDefaultScreen(d);
        w = XCreateSimpleWindow(d, XRootWindow(d, scr), 0, 0, SCR_W * 2, SCR_H * 2, 0, 0, 0);
        XStoreName(d, w, "Air Strike 3D E72 demo (PC test)");
        XSelectInput(d, w, KeyPressMask | KeyReleaseMask);
        XMapWindow(d, w);
        pix = (unsigned *)malloc(SCR_W * 2 * SCR_H * 2 * 4);
        img = XCreateImage(d, XDefaultVisual(d, scr), XDefaultDepth(d, scr), ZPixmap, 0, (char *)pix, SCR_W * 2, SCR_H * 2, 32, 0);
        last = now();
        while (running) {
            double t = now(); int xx, yy;
            while (XPending(d)) {
                XEvent e; unsigned long ks; int bit = 0;
                XNextEvent(d, &e);
                if (e.type != KeyPress && e.type != KeyRelease) continue;
                ks = XLookupKeysym(&e, 0);
                if (ks == 0xff52) bit = KEY_UP; else if (ks == 0xff54) bit = KEY_DOWN;
                else if (ks == 0xff51) bit = KEY_LEFT; else if (ks == 0xff53) bit = KEY_RIGHT;
                else if (ks == 0x20) bit = KEY_FIRE; else if (ks == 0x7a) bit = KEY_MISSILE; else if (ks == 0x31) bit = KEY_AUTOFIRE; else if (ks == 0xff1b) bit = KEY_BACK; else if (ks == 0xff0d) bit = KEY_FIRE;
                if (e.type == KeyPress) keys |= bit; else keys &= ~bit;
            }
            acc += t - last; last = t;
            if (acc > 0.1) acc = 0.1;
            while (acc >= 0.01) { game_tick(keys); acc -= 0.01; }
            if (g_want_exit) running = 0;
            game_render(fb, SCR_W);
            for (yy = 0; yy < SCR_H * 2; yy++) for (xx = 0; xx < SCR_W * 2; xx++) {
                u16 c = fb[(yy >> 1) * SCR_W + (xx >> 1)];
                pix[yy * SCR_W * 2 + xx] = ((c & 0xf800) << 8) | ((c & 0x07e0) << 5) | ((c & 0x1f) << 3);
            }
            XPutImage(d, w, XDefaultGC(d, scr), img, 0, 0, 0, 0, SCR_W * 2, SCR_H * 2);
            XFlush(d);
        }
    }
    return 0;
}

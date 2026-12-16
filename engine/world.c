/* SPDX-License-Identifier: GPL-3.0-or-later
   Air Strike 3D native port for S60v3 FP2 - Copyright (C) 2026 dafidzparkerz
   This program is free software under the GNU GPL v3 or later; see LICENSE. */
#include "aw.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>

float vlen(vec3 a) { return (float)sqrt(vdot(a, a)); }
vec3 vnorm(vec3 a) { float l = vlen(a); return l > 1e-12f ? vmul(a, 1.0f / l) : a; }

typedef struct { u8 *p; } Rd;
static u32 rd_u32(Rd *r) { u32 v; memcpy(&v, r->p, 4); r->p += 4; return v; }
static float rd_f(Rd *r) { float v; memcpy(&v, r->p, 4); r->p += 4; return v; }
static int log2i(int v) { int b = 0; while ((1 << b) < v) b++; return b; }
static void *take(Rd *r, size_t n) { void *m = malloc(n ? n : 1); memcpy(m, r->p, n); r->p += n; return m; }

int world_load(World *w, const char *path)
{
    size_t sz; int i;
    Rd r;
    u8 *d = (u8 *)hb_readfile(path, &sz);
    if (!d || memcmp(d, "AWL1", 4)) return -1;
    memset(w, 0, sizeof(*w));
    r.p = d + 4;
    w->W = (int)rd_u32(&r); w->H = (int)rd_u32(&r);
    for (i = 0; i < 5; i++) w->fog[i] = rd_f(&r);
    for (i = 0; i < 3; i++) w->sun_col[i] = rd_f(&r);
    for (i = 0; i < 3; i++) w->sun_dir[i] = rd_f(&r);
    for (i = 0; i < 3; i++) w->amb[i] = rd_f(&r);
    w->water = rd_f(&r); w->hmin = rd_f(&r); w->hmax = rd_f(&r);
    w->heights = (u8 *)take(&r, w->W * w->H);
    w->ntex = (int)rd_u32(&r);
    w->tex = (Texture *)calloc(w->ntex, sizeof(Texture));
    for (i = 0; i < w->ntex; i++) {
        u16 tw, th; Texture *t = &w->tex[i];
        memcpy(&tw, r.p, 2); memcpy(&th, r.p + 2, 2);
        t->w = tw; t->h = th; t->has_alpha = r.p[4]; t->wbits = log2i(tw); t->hbits = log2i(th);
        r.p += 8;
        t->pix = (u16 *)take(&r, 2 * tw * th);
        t->alpha = t->has_alpha ? (u8 *)take(&r, tw * th) : 0;
    }
    if ((r.p - d) & 1) r.p++;
    w->nverts = (int)rd_u32(&r); w->v = (LVert *)take(&r, w->nverts * sizeof(LVert));
    w->ntris = (int)rd_u32(&r);  w->t = (Tri *)take(&r, w->ntris * sizeof(Tri));
    w->nbands = (int)rd_u32(&r); w->bands = (Band *)take(&r, w->nbands * sizeof(Band));
    w->nparts = (int)rd_u32(&r);
    w->parts = (Part *)calloc(w->nparts, sizeof(Part));
    for (i = 0; i < w->nparts; i++) {
        Part *p = &w->parts[i]; s16 tex;
        memcpy(p->name, r.p, 32); r.p += 32;
        memcpy(&tex, r.p, 2); r.p += 2; p->tex = tex;
        p->nverts = (int)rd_u32(&r);
        p->v = (MVert *)take(&r, p->nverts * sizeof(MVert));
        p->ntags = (int)rd_u32(&r);
        p->tags = (Tag *)take(&r, p->ntags * sizeof(Tag));
    }
    free(d);
    return 0;
}

void world_free(World *w)
{
    int i;
    for (i = 0; i < w->ntex; i++) { free(w->tex[i].pix); free(w->tex[i].alpha); }
    for (i = 0; i < w->nparts; i++) { free(w->parts[i].v); free(w->parts[i].tags); }
    free(w->tex); free(w->heights); free(w->v); free(w->t); free(w->bands); free(w->parts);
    memset(w, 0, sizeof(*w));
}

const Part *world_part(const World *w, const char *name)
{
    int i;
    for (i = 0; i < w->nparts; i++) if (!strcmp(w->parts[i].name, name)) return &w->parts[i];
    return 0;
}

float world_height(const World *w, float x, float z)
{
    float fx = x / 40.0f, fz = z / 40.0f, h;
    int c = (int)floor(fx), r = (int)floor(fz);
    float a = fx - c, b = fz - r;
#define HB(cc, rr) (float)w->heights[((rr) < 0 ? 0 : (rr) >= w->H ? w->H - 1 : (rr)) * w->W + ((cc) < 0 ? 0 : (cc) >= w->W ? w->W - 1 : (cc))]
    h = HB(c, r) * (1 - a) * (1 - b) + HB(c + 1, r) * a * (1 - b) + HB(c, r + 1) * (1 - a) * b + HB(c + 1, r + 1) * a * b;
#undef HB
    return w->hmin + h / 255.0f * (w->hmax - w->hmin);
}

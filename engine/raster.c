/* SPDX-License-Identifier: GPL-3.0-or-later
   Air Strike 3D native port for S60v3 FP2 - Copyright (C) 2026 dafidzparkerz
   This program is free software under the GNU GPL v3 or later; see LICENSE. */
/* Software rasterizer: perspective-correct textured / gouraud triangles, 16-bit z-buffer, RGB565.
   Inner loops are integer-only (ARM11-friendly); per-span divides every 16 pixels. */
#include "aw.h"
#include <string.h>
#include <math.h>
#include <stdlib.h>

#define ZSCALE_BITS 8
#define AFFINE_RATIO 1.12f   /* max/min 1/z over a triangle that may be textured without perspective */

static u16 *g_fb; static int g_pitch;
static u16 g_zb[SCR_W * SCR_H];
static Camera g_cam;
static float g_zscale;
static float g_fog0 = 1e9f, g_fog1 = 2e9f; static int g_fr, g_fg, g_fbl; static u32 g_fogex;
#define EXM 0x07E0F81Fu
#define EX(c) ((((u32)(c)) | ((u32)(c) << 16)) & EXM)
#define UNEX(e) ((u16)((e) | ((e) >> 16)))
void r_set_fog(float a, float b, u16 c) { g_fog0 = a; g_fog1 = b; g_fr = (c >> 11) & 31; g_fg = (c >> 5) & 63; g_fbl = c & 31; g_fogex = EX(c); }
static __inline int iceil(float x) { int i = (int)x; return i + (x > (float)i); }
static const float g_rcp[33] = { 0, 1.f, 1/2.f, 1/3.f, 1/4.f, 1/5.f, 1/6.f, 1/7.f, 1/8.f, 1/9.f, 1/10.f, 1/11.f, 1/12.f, 1/13.f, 1/14.f, 1/15.f, 1/16.f,
    1/17.f, 1/18.f, 1/19.f, 1/20.f, 1/21.f, 1/22.f, 1/23.f, 1/24.f, 1/25.f, 1/26.f, 1/27.f, 1/28.f, 1/29.f, 1/30.f, 1/31.f, 1/32.f };
/* saturating add of two expanded colours */
static __inline u32 ex_add(u32 a, u32 b) { u32 s = a + b, o = s & 0x08010020u; return (s | (o - (o >> 5)) | ((o >> 6) & 0x00200000u)) & EXM; }
#define FOG(c, fz) (fz <= 0 ? c : (u16)(((((c >> 11) & 31) * (256 - fz) + g_fr * fz) >> 8) << 11 | (((((c >> 5) & 63) * (256 - fz) + g_fg * fz) >> 8) << 5) | (((c & 31) * (256 - fz) + g_fbl * fz) >> 8)))
                 /* iz * g_zscale -> 0..65535 */
int r_stat_tris;
/* sampled profile (one frame in 32): time spent inside the span loops vs the whole pass */
double hb_now(void);
int g_rprof, g_rp_n, g_rp_px, g_rp_lines; double g_rp_span;
#ifdef RSTAT
long st_cat[8], st_tri, st_line, st_span, st_px, st_pxw, st_fast, st_gour;
#define ST(x) x
#else
#define ST(x)
#endif

void r_init(u16 *fb, int pitch) { g_fb = fb; g_pitch = pitch; }

void r_clear(u16 color)
{
    int y, x;
    u32 c2 = color | ((u32)color << 16);
    for (y = 0; y < SCR_H; y++) {
        u32 *row = (u32 *)(g_fb + y * g_pitch);
        for (x = 0; x < SCR_W / 2; x++) row[x] = c2;
    }
    memset(g_zb, 0, sizeof(g_zb));
    r_stat_tris = 0;
}

void camera_lookat(Camera *c, vec3 eye, vec3 target)
{
    vec3 f = vnorm(vsub(target, eye));
    vec3 up = v3(0, 1, 0);
    vec3 r = vcross(up, f);                 /* left-handed: right = up x forward */
    if (vlen(r) < 1e-4f) r = v3(1, 0, 0);
    r = vnorm(r);
    up = vcross(f, r);
    c->m[0][0] = r.x;  c->m[0][1] = r.y;  c->m[0][2] = r.z;
    c->m[1][0] = up.x; c->m[1][1] = up.y; c->m[1][2] = up.z;
    c->m[2][0] = f.x;  c->m[2][1] = f.y;  c->m[2][2] = f.z;
    c->pos = eye;
}

void r_set_camera(const Camera *c)
{
    g_cam = *c;
    g_zscale = 65535.0f * c->znear * 0.999f;
}

/* clip-space vertex: camera coords + attributes */
typedef struct { float x, y, z, u, v, s, r, g, b, f; } CV;
/* screen vertex */
typedef struct { float sx, sy, iz, uz, vz, s, r, g, b, f, z; } SV;

typedef struct {
    const Texture *tex;
    int flags;
    int gouraud_rgb;
} DrawState;

/* ---- enemy outline (port addition): models drawn while r_outline_mark(1) is set fill a coverage mask;
   r_outline_draw() then paints the pixels just outside the covered area. */
static u8 g_omask[SCR_W * SCR_H];
static int g_omark, g_ox0 = SCR_W, g_ox1, g_oy0 = SCR_H, g_oy1;
void r_outline_mark(int on) { g_omark = on; }
void r_outline_draw(u16 color)
{
    int x, y, x0 = g_ox0 - 1, x1 = g_ox1 + 1, y0 = g_oy0 - 1, y1 = g_oy1 + 1;
    u32 ce = EX(color);
    if (g_ox0 >= g_ox1) return;
    if (x0 < 1) x0 = 1; if (x1 > SCR_W - 1) x1 = SCR_W - 1; if (y0 < 1) y0 = 1; if (y1 > SCR_H - 1) y1 = SCR_H - 1;
    for (y = y0; y < y1; y++) {
        const u8 *m = g_omask + y * SCR_W; u16 *dst = g_fb + y * g_pitch;
        for (x = x0; x < x1; x++)
            if (!m[x] && (m[x - 1] | m[x + 1] | m[x - SCR_W] | m[x + SCR_W]))
                dst[x] = UNEX(((ce * 3 + EX(dst[x])) >> 2) & EXM);   /* 75% red: thin, still shows what is behind */
    }
    y0 = g_oy0; y1 = g_oy1;
    for (y = y0; y < y1; y++) memset(g_omask + y * SCR_W + g_ox0, 0, g_ox1 - g_ox0);
    g_ox0 = SCR_W; g_ox1 = 0; g_oy0 = SCR_H; g_oy1 = 0;
}

/* ---- tight span loops (kept out of raster_tri so the old GCCE 3.4 keeps everything in core registers).
   u is 16.16, v is pre-shifted left by wbits; texel byte offset = ((u >> 15) & um) + ((v >> 15) & vm). */
typedef struct { const u8 *tp; const u8 *ap; u32 um, vm; int z, dz; u32 u, du, v, dv; u32 m, fadd; } SpanP;
/* d walks the frame buffer; the z-buffer entry is at the constant byte distance zo; light*fog is one 0..32 factor m */
#define SP_LOAD const u8 *tp = p->tp; u32 um = p->um, vm = p->vm, u = p->u, du = p->du, v = p->v, dv = p->dv; int z = p->z, dz = p->dz; u16 *end = d + n
#define SP_Z (*(u16 *)((u8 *)d + zo))
#define SP_OFF (((u >> 15) & um) + ((v >> 15) & vm))
#define SP_STEP d++; z += dz; u += du; v += dv
#define SP_HALF(c, d0) (u16)((((c) & 0xF7DE) >> 1) + (((d0) & 0xF7DE) >> 1))
static void span_plain(u16 *d, long zo, int n, const SpanP *p)
{
    SP_LOAD;
    do { int zz = z >> ZSCALE_BITS; if (zz > SP_Z) { *d = *(const u16 *)(tp + SP_OFF); SP_Z = (u16)zz; } SP_STEP; } while (d != end);
}
static void span_lf(u16 *d, long zo, int n, const SpanP *p)
{
    SP_LOAD; u32 m = p->m, fadd = p->fadd;
    do { int zz = z >> ZSCALE_BITS; if (zz > SP_Z) { u32 e = EX(*(const u16 *)(tp + SP_OFF)); e = ((e * m + fadd) >> 5) & EXM; *d = UNEX(e); SP_Z = (u16)zz; } SP_STEP; } while (d != end);
}
static void span_plain_a(u16 *d, long zo, int n, const SpanP *p)
{
    SP_LOAD; const u8 *ap = p->ap;
    do { int zz = z >> ZSCALE_BITS; if (zz > SP_Z) { u32 o = SP_OFF; if (ap[o >> 1] >= 128) { *d = *(const u16 *)(tp + o); SP_Z = (u16)zz; } } SP_STEP; } while (d != end);
}
static void span_lf_a(u16 *d, long zo, int n, const SpanP *p)
{
    SP_LOAD; const u8 *ap = p->ap; u32 m = p->m, fadd = p->fadd;
    do { int zz = z >> ZSCALE_BITS; if (zz > SP_Z) { u32 o = SP_OFF; if (ap[o >> 1] >= 128) { u32 e = EX(*(const u16 *)(tp + o)); e = ((e * m + fadd) >> 5) & EXM; *d = UNEX(e); SP_Z = (u16)zz; } } SP_STEP; } while (d != end);
}
static void span_half(u16 *d, long zo, int n, const SpanP *p)
{
    SP_LOAD;
    do { if ((z >> ZSCALE_BITS) > SP_Z) { u16 c = *(const u16 *)(tp + SP_OFF); *d = SP_HALF(c, *d); } SP_STEP; } while (d != end);
}
static void span_half_lf(u16 *d, long zo, int n, const SpanP *p)
{
    SP_LOAD; u32 m = p->m, fadd = p->fadd;
    do { if ((z >> ZSCALE_BITS) > SP_Z) { u32 e = EX(*(const u16 *)(tp + SP_OFF)); u16 c; e = ((e * m + fadd) >> 5) & EXM; c = UNEX(e); *d = SP_HALF(c, *d); } SP_STEP; } while (d != end);
}

static void raster_tri(const SV *v0, const SV *v1, const SV *v2, const DrawState *ds)
{
    const SV *t;
    float area, inv, dx1, dy1, dx2, dy2;
    float d_f_dx, d_f_dy, d_iz_dx, d_iz_dy, d_uz_dx = 0, d_uz_dy = 0, d_vz_dx = 0, d_vz_dy = 0, d_s_dx, d_s_dy;
    float d_r_dx = 0, d_r_dy = 0, d_g_dx = 0, d_g_dy = 0, d_b_dx = 0, d_b_dy = 0;
    int y, ystart, yend, ymid;
    float xl_step_long, xs_short1, xs_short2;
    float xa, xb, cx, r_iz, r_uz, r_vz, r_s, r_f, r_r, r_g, r_b;
    int dz_fx, ds_fx, df_fx, dr = 0, dg = 0, db = 0;
    /* affine texturing when the depth hardly varies over the triangle (terrain cells, models): no per-span divides */
    int affine = 0, du_aff = 0, dv_aff = 0;
    float d_u_dx = 0, d_u_dy = 0, d_v_dx = 0, d_v_dy = 0, r_u = 0, r_v = 0;
    const Texture *tex = ds->tex;
    int half = ds->flags & TF_HALF, add = ds->flags & 32, mul = ds->flags & 128;
    int atest = tex && tex->alpha != 0;
    int zwrite = !(ds->flags & (TF_HALF | 32 | 128));
    int umask = tex ? tex->w - 1 : 0, vmask = tex ? tex->h - 1 : 0, wb = tex ? tex->wbits : 0;
    /* fast span loops: everything but additive/multiply, outlined alpha-tested parts (per-pixel mask) and huge textures */
    int fastok = tex && !add && !mul && !(atest && g_omark) && !(atest && half) && tex->wbits + tex->hbits <= 16
                 && zwrite == !half;

    /* sort by y */
    if (v1->sy < v0->sy) { t = v0; v0 = v1; v1 = t; }
    if (v2->sy < v0->sy) { t = v0; v0 = v2; v2 = t; }
    if (v2->sy < v1->sy) { t = v1; v1 = v2; v2 = t; }

    dx1 = v1->sx - v0->sx; dy1 = v1->sy - v0->sy;
    dx2 = v2->sx - v0->sx; dy2 = v2->sy - v0->sy;
    area = dx1 * dy2 - dx2 * dy1;
    if (area > -0.01f && area < 0.01f) return;
    inv = 1.0f / area;
#define GRAD(F, DX, DY) { float a1 = v1->F - v0->F, a2 = v2->F - v0->F; DX = (a1 * dy2 - a2 * dy1) * inv; DY = (a2 * dx1 - a1 * dx2) * inv; }
    GRAD(iz, d_iz_dx, d_iz_dy);
    GRAD(s, d_s_dx, d_s_dy);
    GRAD(f, d_f_dx, d_f_dy);
    if (ds->gouraud_rgb) { GRAD(r, d_r_dx, d_r_dy); GRAD(g, d_g_dx, d_g_dy); GRAD(b, d_b_dx, d_b_dy); }
    if (tex) {
        float a0 = v0->iz, a1 = v1->iz, a2 = v2->iz, mn = a0, mx = a0;
        if (a1 < mn) mn = a1; if (a1 > mx) mx = a1; if (a2 < mn) mn = a2; if (a2 > mx) mx = a2;
        if (mx < mn * AFFINE_RATIO) {
            float u0 = v0->uz * v0->z, q0 = v0->vz * v0->z;
            float u1 = v1->uz * v1->z - u0, u2 = v2->uz * v2->z - u0, q1 = v1->vz * v1->z - q0, q2 = v2->vz * v2->z - q0;
            d_u_dx = (u1 * dy2 - u2 * dy1) * inv; d_u_dy = (u2 * dx1 - u1 * dx2) * inv;
            d_v_dx = (q1 * dy2 - q2 * dy1) * inv; d_v_dy = (q2 * dx1 - q1 * dx2) * inv;
            if (d_u_dx > -4096 && d_u_dx < 4096 && d_v_dx > -4096 && d_v_dx < 4096) {   /* slivers keep the perspective path */
                du_aff = (int)(d_u_dx * 65536.0f); dv_aff = (int)(d_v_dx * 65536.0f);
                r_u = u0; r_v = q0;        /* value at v0, moved to the first row below */
                affine = 1;
            } else d_u_dx = d_u_dy = d_v_dx = d_v_dy = 0;
        }
        if (!affine) {
            GRAD(uz, d_uz_dx, d_uz_dy);
            GRAD(vz, d_vz_dx, d_vz_dy);
        }
    }
#undef GRAD

    ystart = iceil(v0->sy - 0.5f); if (ystart < 0) ystart = 0;
    ymid   = iceil(v1->sy - 0.5f);
    yend   = iceil(v2->sy - 0.5f); if (yend > SCR_H) yend = SCR_H;
    xl_step_long = (v2->sy - v0->sy) > 0 ? (v2->sx - v0->sx) / (v2->sy - v0->sy) : 0;
    xs_short1 = (v1->sy - v0->sy) > 0 ? (v1->sx - v0->sx) / (v1->sy - v0->sy) : 0;
    xs_short2 = (v2->sy - v1->sy) > 0 ? (v2->sx - v1->sx) / (v2->sy - v1->sy) : 0;

    ST(st_tri++;)
    if (ystart >= yend) return;
    {
        /* per-triangle constants; per-row values are stepped incrementally (cheap on the VFP, no float compares) */
        float zs = g_zscale * (1 << ZSCALE_BITS), fy0 = ystart + 0.5f - v0->sy;
        dz_fx = (int)(d_iz_dx * zs); ds_fx = (int)(d_s_dx * 256.0f); df_fx = (int)(d_f_dx * 65536.0f);
        if (ds->gouraud_rgb) { dr = (int)(d_r_dx * 256.0f); dg = (int)(d_g_dx * 256.0f); db = (int)(d_b_dx * 256.0f); }
        r_iz = v0->iz + d_iz_dy * fy0; r_uz = v0->uz + d_uz_dy * fy0; r_vz = v0->vz + d_vz_dy * fy0;
        r_s = v0->s + d_s_dy * fy0; r_f = v0->f + d_f_dy * fy0;
        r_r = v0->r + d_r_dy * fy0; r_g = v0->g + d_g_dy * fy0; r_b = v0->b + d_b_dy * fy0;
        r_u += d_u_dy * fy0; r_v += d_v_dy * fy0;
        cx = 0.5f - v0->sx;
        xa = v0->sx + fy0 * xl_step_long - 0.5f;
        xb = ystart < ymid ? v0->sx + fy0 * xs_short1 - 0.5f : v1->sx + (ystart + 0.5f - v1->sy) * xs_short2 - 0.5f;
    }
    for (y = ystart; y < yend; y++, xa += xl_step_long, xb += (y <= ymid ? xs_short1 : xs_short2),
             r_iz += d_iz_dy, r_uz += d_uz_dy, r_vz += d_vz_dy, r_u += d_u_dy, r_v += d_v_dy, r_s += d_s_dy, r_f += d_f_dy, r_r += d_r_dy, r_g += d_g_dy, r_b += d_b_dy) {
        int x0, x1, x;
        float fx, iz, uz, vz;
        u16 *dst, *zb;
        int f_fx, s_fx, r_fx = 0, g_fx = 0, b_fx = 0, z_fx;
        if (y == ymid && y > ystart) xb = v1->sx + (y + 0.5f - v1->sy) * xs_short2 - 0.5f;
        /* ceil without a float compare: valid for |x| < 2^30, larger values end up clamped */
        x0 = 16384 - (int)(16384.0f - xa); x1 = 16384 - (int)(16384.0f - xb);
        if (x0 > x1) { x = x0; x0 = x1; x1 = x; }
        if (x0 < 0) x0 = 0; if (x1 > SCR_W) x1 = SCR_W;
        if (x0 >= x1) continue;
        if (g_omark && zwrite && !atest) {           /* enemy outline: remember the covered span (opaque surfaces only) */
            memset(g_omask + y * SCR_W + x0, 1, x1 - x0);
            if (x0 < g_ox0) g_ox0 = x0; if (x1 > g_ox1) g_ox1 = x1; if (y < g_oy0) g_oy0 = y; if (y >= g_oy1) g_oy1 = y + 1;
        }
        ST(st_line++; st_px += x1 - x0;)
        g_rp_lines += g_rprof;
        fx = (float)x0 + cx;
        iz = r_iz + d_iz_dx * fx; uz = r_uz + d_uz_dx * fx; vz = r_vz + d_vz_dx * fx;
        s_fx = (int)((r_s + d_s_dx * fx) * 256.0f);
        f_fx = (int)((r_f + d_f_dx * fx) * 65536.0f);
        z_fx = (int)(iz * g_zscale * (1 << ZSCALE_BITS));
        if (ds->gouraud_rgb) {
            r_fx = (int)((r_r + d_r_dx * fx) * 256.0f);
            g_fx = (int)((r_g + d_g_dx * fx) * 256.0f);
            b_fx = (int)((r_b + d_b_dx * fx) * 256.0f);
        }
        dst = g_fb + y * g_pitch; zb = g_zb + y * SCR_W;

        if (!tex) {
            ST(st_gour += x1 - x0;)
            for (x = x0; x < x1; x++) {
                int zz = z_fx >> ZSCALE_BITS;
                if (zz > zb[x]) {
                    int rr = r_fx >> 8, gg = g_fx >> 8, bb = b_fx >> 8;
                    u16 c;
                    if (rr < 0) rr = 0; if (rr > 255) rr = 255;
                    if (gg < 0) gg = 0; if (gg > 255) gg = 255;
                    if (bb < 0) bb = 0; if (bb > 255) bb = 255;
                    c = (u16)(((rr >> 3) << 11) | ((gg >> 2) << 5) | (bb >> 3));
                    { int fz = f_fx >> 8; if (fz > 256) fz = 256; c = FOG(c, fz); }
                    if (half) c = (u16)(((c & 0xF7DE) >> 1) + ((dst[x] & 0xF7DE) >> 1));
                    if (add) { u32 rr = (c & 0xF800) + (dst[x] & 0xF800), gg = (c & 0x07E0) + (dst[x] & 0x07E0), bb = (c & 0x1F) + (dst[x] & 0x1F);
                        if (rr > 0xF800) rr = 0xF800; if (gg > 0x07E0) gg = 0x07E0; if (bb > 0x1F) bb = 0x1F; c = (u16)(rr | gg | bb); }
                    dst[x] = c;
                    if (zwrite) zb[x] = (u16)zz;
                }
                z_fx += dz_fx; r_fx += dr; g_fx += dg; b_fx += db; f_fx += df_fx;
            }
            continue;
        }

        /* textured: subdivide into 32-pixel spans */
        x = x0;
        {
            int u_fx, v_fx;
            if (affine) { u_fx = (int)((r_u + d_u_dx * fx) * 65536.0f); v_fx = (int)((r_v + d_v_dx * fx) * 65536.0f); }
            else { float w = 1.0f / iz; u_fx = (int)(uz * w * 65536.0f); v_fx = (int)(vz * w * 65536.0f); }
            while (x < x1) {
                int n = x1 - x; int du, dv, i;
                float iz2 = 0, uz2 = 0, vz2 = 0, w2;
                int u2, v2;
                ST(st_span++;)
                if (affine) {                   /* nearly constant depth: plain linear u/v, no divides */
                    if (n > 64) n = 64;
                    du = du_aff; dv = dv_aff; u2 = u_fx + du * n; v2 = v_fx + dv * n;
                } else {
                    if (n > 32) n = 32;
                    iz2 = iz + d_iz_dx * n; uz2 = uz + d_uz_dx * n; vz2 = vz + d_vz_dx * n;
                    w2 = 1.0f / iz2;
                    u2 = (int)(uz2 * w2 * 65536.0f); v2 = (int)(vz2 * w2 * 65536.0f);
                    if (n == 32) { du = (u2 - u_fx) >> 5; dv = (v2 - v_fx) >> 5; }
                    else { du = (int)((float)(u2 - u_fx) * g_rcp[n]); dv = (int)((float)(v2 - v_fx) * g_rcp[n]); }
                }
                /* fast spans: light and fog taken once at the middle of the span (they barely change over 32 pixels) */
                if (fastok) {
                    SpanP sp;
                    int k = ((s_fx + ds_fx * (n >> 1)) + 1024) >> 11, a = (f_fx + df_fx * (n >> 1)) >> 11, plain;
                    if (k > 32) k = 32; if (k < 0) k = 0; if (a < 0) a = 0; if (a > 32) a = 32;
                    plain = k == 32 && a == 0;
                    sp.tp = (const u8 *)tex->pix; sp.ap = tex->alpha; sp.um = (u32)umask << 1; sp.vm = (u32)vmask << (wb + 1);
                    sp.z = z_fx; sp.dz = dz_fx; sp.u = (u32)u_fx; sp.du = (u32)du; sp.v = (u32)v_fx << wb; sp.dv = (u32)dv << wb;
                    sp.m = (u32)((k * (32 - a) + 16) >> 5); sp.fadd = g_fogex * (u32)a;
                    ST(st_fast += n;)
                    {
                        long zo = (long)((u8 *)zb - (u8 *)dst);
                        void (*fn)(u16 *, long, int, const SpanP *) = half ? (plain ? span_half : span_half_lf) : atest ? (plain ? span_plain_a : span_lf_a) : (plain ? span_plain : span_lf);
                        if (g_rprof) { double t0 = hb_now(); fn(dst + x, zo, n, &sp); g_rp_span += hb_now() - t0; g_rp_n++; g_rp_px += n; }
                        else fn(dst + x, zo, n, &sp);
                    }
                    x += n; z_fx += dz_fx * n; s_fx += ds_fx * n; f_fx += df_fx * n;
                    iz = iz2; uz = uz2; vz = vz2; u_fx = u2; v_fx = v2;
                    continue;
                }
                ST(st_cat[(atest?1:0)|(half?2:0)|((add||mul)?4:0)] += n; if(!atest&&!half&&!add&&!mul){ if (f_fx>0||f_fx + df_fx * n > 0) st_cat[6]+=n; if ((s_fx >> 8) < 255 || ((s_fx + ds_fx * n) >> 8) < 255) st_cat[7]+=n;})
                for (i = 0; i < n; i++, x++) {
                    int zz = z_fx >> ZSCALE_BITS;
                    if (zz > zb[x]) {
                        int ti = ((((v_fx >> 16) & vmask)) << wb) + ((u_fx >> 16) & umask);
                        if (!atest || tex->alpha[ti] >= 128) {
                            u32 e = EX(tex->pix[ti]);
                            int k = (s_fx + 1024) >> 11, a = f_fx >> 11;
                            u16 c;
                            if (k < 32) { if (k < 0) k = 0; e = ((e * k) >> 5) & EXM; }
                            if (a > 0) { if (a > 32) a = 32; e = ((e * (32 - a) + g_fogex * a) >> 5) & EXM; }
                            if (add) e = ex_add(e, EX(dst[x]));
                            c = UNEX(e);
                            if (half) c = (u16)(((c & 0xF7DE) >> 1) + ((dst[x] & 0xF7DE) >> 1));
                            if (mul) { u16 d0 = dst[x]; c = (u16)(((((c >> 11) * (d0 >> 11)) >> 5) << 11) | (((((c >> 5) & 63) * ((d0 >> 5) & 63)) >> 6) << 5) | (((c & 31) * (d0 & 31)) >> 5)); }
                            dst[x] = c;
                            if (zwrite) zb[x] = (u16)zz;
                            if (atest && g_omark) { g_omask[y * SCR_W + x] = 1; if (x < g_ox0) g_ox0 = x; if (x >= g_ox1) g_ox1 = x + 1; if (y < g_oy0) g_oy0 = y; if (y >= g_oy1) g_oy1 = y + 1; }
                        }
                    }
                    z_fx += dz_fx; s_fx += ds_fx; u_fx += du; v_fx += dv; f_fx += df_fx;
                }
                iz = iz2; uz = uz2; vz = vz2; u_fx = u2; v_fx = v2;
            }
        }
    }
}

/* transform world point into camera space */
static __inline void to_cam(float wx, float wy, float wz, CV *o)
{
    float x = wx - g_cam.pos.x, y = wy - g_cam.pos.y, z = wz - g_cam.pos.z;
    o->x = g_cam.m[0][0] * x + g_cam.m[0][1] * y + g_cam.m[0][2] * z;
    o->y = g_cam.m[1][0] * x + g_cam.m[1][1] * y + g_cam.m[1][2] * z;
    o->z = g_cam.m[2][0] * x + g_cam.m[2][1] * y + g_cam.m[2][2] * z;
}

static void project(const CV *c, SV *s, const Texture *tex)
{
    float iz = 1.0f / c->z;
    float tw = tex ? (float)tex->w : 1.0f, th = tex ? (float)tex->h : 1.0f;
    s->sx = SCR_W * 0.5f + c->x * g_cam.fov_scale * iz;
    s->sy = SCR_H * 0.5f - c->y * g_cam.fov_scale * iz;
    s->iz = iz;
    s->uz = c->u * tw * iz; s->vz = c->v * th * iz;
    s->s = c->s; s->r = c->r; s->g = c->g; s->b = c->b; s->f = c->f; s->z = c->z;
}

static void lerp_cv(const CV *a, const CV *b, float t, CV *o)
{
    o->x = a->x + (b->x - a->x) * t; o->y = a->y + (b->y - a->y) * t; o->z = a->z + (b->z - a->z) * t;
    o->u = a->u + (b->u - a->u) * t; o->v = a->v + (b->v - a->v) * t; o->s = a->s + (b->s - a->s) * t;
    o->r = a->r + (b->r - a->r) * t; o->g = a->g + (b->g - a->g) * t; o->b = a->b + (b->b - a->b) * t; o->f = a->f + (b->f - a->f) * t;
}

int r_cull_sign = 1;   /* which winding is front-facing */

/* clip against near plane, cull, project and raster */
static void draw_cv_tri(const CV *a, const CV *b, const CV *c, const DrawState *ds, int cull)
{
    CV in[3], out[4];
    SV sv[4];
    int n = 0, i;
    float zn = g_cam.znear;
    if (a->z < zn && b->z < zn && c->z < zn) return;
    if (a->z > g_cam.zfar && b->z > g_cam.zfar && c->z > g_cam.zfar) return;
    /* frustum side rejection (cheap) */
    {
        float f = g_cam.fov_scale, hw = SCR_W * 0.5f, hh = SCR_H * 0.5f;
        if (a->x * f > hw * a->z && b->x * f > hw * b->z && c->x * f > hw * c->z) return;
        if (-a->x * f > hw * a->z && -b->x * f > hw * b->z && -c->x * f > hw * c->z) return;
        if (a->y * f > hh * a->z && b->y * f > hh * b->z && c->y * f > hh * c->z) return;
        if (-a->y * f > hh * a->z && -b->y * f > hh * b->z && -c->y * f > hh * c->z) return;
    }
    if (a->f >= 0.999f && b->f >= 0.999f && c->f >= 0.999f && !(ds->flags & (TF_HALF | 32 | 128)) && !ds->tex) return;
    if (a->f >= 0.999f && b->f >= 0.999f && c->f >= 0.999f && !(ds->flags & (TF_HALF | 32 | 128))) return;
    if (a->z >= zn && b->z >= zn && c->z >= zn) {      /* no near clipping: project straight from the inputs */
        project(a, &sv[0], ds->tex); project(b, &sv[1], ds->tex); project(c, &sv[2], ds->tex);
        if (cull) {
            float ar = (sv[1].sx - sv[0].sx) * (sv[2].sy - sv[0].sy) - (sv[2].sx - sv[0].sx) * (sv[1].sy - sv[0].sy);
            if (ar * r_cull_sign <= 0) return;
        }
        r_stat_tris++;
        raster_tri(&sv[0], &sv[1], &sv[2], ds);
        return;
    }
    in[0] = *a; in[1] = *b; in[2] = *c;
    for (i = 0; i < 3; i++) {
        const CV *p = &in[i], *q = &in[(i + 1) % 3];
        int pin = p->z >= zn, qin = q->z >= zn;
        if (pin) out[n++] = *p;
        if (pin != qin) { float t = (zn - p->z) / (q->z - p->z); lerp_cv(p, q, t, &out[n++]); }
    }
    if (n < 3) return;
    for (i = 0; i < n; i++) project(&out[i], &sv[i], ds->tex);
    if (cull) {
        float ar = (sv[1].sx - sv[0].sx) * (sv[2].sy - sv[0].sy) - (sv[2].sx - sv[0].sx) * (sv[1].sy - sv[0].sy);
        if (ar * r_cull_sign <= 0) return;
    }
    r_stat_tris++;
    raster_tri(&sv[0], &sv[1], &sv[2], ds);
    if (n == 4) raster_tri(&sv[0], &sv[2], &sv[3], ds);
}

static __inline float fogf(float z)
{
    float f = (z - g_fog0) / (g_fog1 - g_fog0);
    return f < 0 ? 0 : f > 1 ? 1 : f;
}

/* ---------------- world (static, banded) ---------------- */
/* per-vertex cache for one frame: camera-space vertex, outcode, and (when in front of the near plane) its projection */
typedef struct { CV c; SV s; const Texture *stex; int oc; } WV;
static WV *g_wcache; static u32 *g_wstamp; static int g_wcache_n; static u32 g_frame = 1;
enum { OC_NEAR = 1, OC_FAR = 2, OC_L = 4, OC_R = 8, OC_T = 16, OC_B = 32, OC_FOG = 64 };

static __inline WV *wvert(const World *W, u32 i)
{
    WV *w = &g_wcache[i];
    if (g_wstamp[i] != g_frame) {
        const LVert *v = &W->v[i];
        CV *c = &w->c;
        float f = g_cam.fov_scale, hw = SCR_W * 0.5f, hh = SCR_H * 0.5f, xf, yf;
        int oc = 0;
        g_wstamp[i] = g_frame;
        to_cam(v->x, v->y, v->z, c);
        c->u = v->u; c->v = v->v; c->s = v->lum; c->f = fogf(c->z);
        c->r = c->g = c->b = v->lum;
        xf = c->x * f; yf = c->y * f;
        if (c->z < g_cam.znear) oc |= OC_NEAR;
        if (c->z > g_cam.zfar) oc |= OC_FAR;
        if (xf > hw * c->z) oc |= OC_R;
        if (-xf > hw * c->z) oc |= OC_L;
        if (yf > hh * c->z) oc |= OC_T;
        if (-yf > hh * c->z) oc |= OC_B;
        if (c->f >= 0.999f) oc |= OC_FOG;
        w->oc = oc; w->stex = (const Texture *)-1;
    }
    return w;
}

static __inline const SV *wproj(WV *w, const Texture *tex)
{
    if (w->stex != tex) { project(&w->c, &w->s, tex); w->stex = tex; }
    return &w->s;
}

void r_draw_world(const World *W, int band0, int band1)
{
    int pass, b;
    u32 i;
    if (g_wcache_n < W->nverts) {
        free(g_wcache); free(g_wstamp);
        g_wcache = (WV *)malloc(W->nverts * sizeof(WV)); g_wstamp = (u32 *)calloc(W->nverts, 4);
        g_wcache_n = W->nverts;
    }
    g_frame++;
    if (band0 < 0) band0 = 0; if (band1 > W->nbands) band1 = W->nbands;
    for (pass = 0; pass < 2; pass++)
        for (b = 0; b < band1 - band0; b++) {
            /* opaque pass near->far (z-buffer rejects hidden pixels early), translucent pass far->near */
            const Band *bd = &W->bands[pass ? band1 - 1 - b : band0 + b];
            for (i = bd->first; i < bd->first + bd->count; i++) {
                const Tri *t = &W->t[i];
                DrawState ds;
                WV *a, *bb, *c;
                int alpha = (t->flags & TF_HALF) != 0, cull, oa, ob, ocx;
                if (alpha != pass) continue;
                a = wvert(W, t->a); bb = wvert(W, t->b); c = wvert(W, t->c);
                oa = a->oc; ob = bb->oc; ocx = c->oc;
                if (oa & ob & ocx & (OC_NEAR | OC_FAR | OC_L | OC_R | OC_T | OC_B)) continue;   /* all outside one plane */
                if ((oa & ob & ocx & OC_FOG) && !(t->flags & (TF_HALF | 32 | 128))) continue;    /* fully fogged opaque */
                ds.tex = t->tex >= 0 ? &W->tex[t->tex] : 0;
                ds.flags = t->flags;
                ds.gouraud_rgb = ds.tex == 0;
                cull = !(t->flags & (TF_NOCULL | TF_HALF));
                if ((oa | ob | ocx) & OC_NEAR) { draw_cv_tri(&a->c, &bb->c, &c->c, &ds, cull); continue; }
                {   /* common case: no near clipping, projections shared between the triangles of a vertex */
                    const SV *s0 = wproj(a, ds.tex), *s1 = wproj(bb, ds.tex), *s2 = wproj(c, ds.tex);
                    if (cull) {
                        float ar = (s1->sx - s0->sx) * (s2->sy - s0->sy) - (s2->sx - s0->sx) * (s1->sy - s0->sy);
                        if (ar * r_cull_sign <= 0) continue;
                    }
                    r_stat_tris++;
                    raster_tri(s0, s1, s2, &ds);
                }
            }
        }
}

/* ---------------- model part (dynamic, per-vertex sun light) ---------------- */
static vec3 g_sun = { 0, 1, 0 }; static float g_amb = 0.4f;
void r_set_sun(vec3 dir, float amb) { g_sun = dir; g_amb = amb; }

void r_draw_part(const World *W, const Part *P, const float rot[3][3], vec3 pos, float scale)
{
    int i;
    DrawState ds;
    ds.tex = P->tex >= 0 ? &W->tex[P->tex] : 0;
    ds.flags = ds.tex && ds.tex->alpha ? TF_ALPHA : 0;
    ds.gouraud_rgb = ds.tex == 0;
    for (i = 0; i + 2 < P->nverts; i += 3) {
        CV c[3]; int k;
        for (k = 0; k < 3; k++) {
            const MVert *v = &P->v[i + k];
            float wx = (rot[0][0] * v->x + rot[0][1] * v->y + rot[0][2] * v->z) * scale + pos.x;
            float wy = (rot[1][0] * v->x + rot[1][1] * v->y + rot[1][2] * v->z) * scale + pos.y;
            float wz = (rot[2][0] * v->x + rot[2][1] * v->y + rot[2][2] * v->z) * scale + pos.z;
            float nx = rot[0][0] * v->nx + rot[0][1] * v->ny + rot[0][2] * v->nz;
            float ny = rot[1][0] * v->nx + rot[1][1] * v->ny + rot[1][2] * v->nz;
            float nz = rot[2][0] * v->nx + rot[2][1] * v->ny + rot[2][2] * v->nz;
            float l = nx * g_sun.x + ny * g_sun.y + nz * g_sun.z;
            if (l < 0) l = 0;
            l = g_amb + (1.0f - g_amb) * l;
            to_cam(wx, wy, wz, &c[k]);
            c[k].u = v->u; c[k].v = v->v; c[k].s = 255.0f * l; c[k].f = fogf(c[k].z);
            c[k].r = c[k].g = c[k].b = 255.0f * l;
        }
        draw_cv_tri(&c[0], &c[1], &c[2], &ds, 0);
    }
}

void r_put_pixel(int x, int y, u16 c)
{
    if ((unsigned)x < SCR_W && (unsigned)y < SCR_H) g_fb[y * g_pitch + x] = c;
}

/* bounding sphere (original Z-up coordinates) against the view frustum and the fog end */
int r_sphere_visible(const float pos[3], float r, int fog)
{
    CV o; float f = g_cam.fov_scale, hw = SCR_W * 0.5f, hh = SCR_H * 0.5f;
    float nx = (float)sqrt(f * f + hw * hw), ny = (float)sqrt(f * f + hh * hh);
    to_cam(pos[0], pos[2], pos[1], &o);
    if (o.z + r < g_cam.znear) return 0;
    if (o.z - r > g_cam.zfar || (fog && o.z - r > g_fog1)) return 0;
    if (o.x * f - hw * o.z > r * nx || -o.x * f - hw * o.z > r * nx) return 0;
    if (o.y * f - hh * o.z > r * ny || -o.y * f - hh * o.z > r * ny) return 0;
    return 1;
}

/* ---------------- dynamic models in original Z-up space ---------------- */
void r_draw_model(const Texture *tex, const MVert *V, int n, const float rot[3][3], const float pos[3], int flags, float scale, float bright)
{
    int i;
    DrawState ds;
    ds.tex = tex;
    ds.flags = (tex && tex->alpha ? TF_ALPHA : 0) | (flags & 32);
    ds.gouraud_rgb = tex == 0;
    for (i = 0; i + 2 < n; i += 3) {
        CV c[3]; int k;
        for (k = 0; k < 3; k++) {
            const MVert *v = &V[i + k];
            float wx = (rot[0][0] * v->x + rot[0][1] * v->y + rot[0][2] * v->z) * scale + pos[0];
            float wy = (rot[1][0] * v->x + rot[1][1] * v->y + rot[1][2] * v->z) * scale + pos[1];
            float wz = (rot[2][0] * v->x + rot[2][1] * v->y + rot[2][2] * v->z) * scale + pos[2];
            float nx = rot[0][0] * v->nx + rot[0][1] * v->ny + rot[0][2] * v->nz;
            float ny = rot[1][0] * v->nx + rot[1][1] * v->ny + rot[1][2] * v->nz;
            float nz = rot[2][0] * v->nx + rot[2][1] * v->ny + rot[2][2] * v->nz;
            /* Z-up -> engine Y-up: (x, z, y) */
            float l = nx * g_sun.x + nz * g_sun.y + ny * g_sun.z;
            if (l < 0) l = (flags & 16) ? -l : 0;
            l = g_amb + (1.0f - g_amb) * l;
            if (flags & (32 | 64)) l = 1.0f;
            l *= bright;
            to_cam(wx, wz, wy, &c[k]);
            c[k].u = v->u; c[k].v = v->v; c[k].s = 255.0f * l; c[k].f = (flags & 32) ? 0 : fogf(c[k].z);
            c[k].r = c[k].g = c[k].b = 255.0f * l;
        }
        draw_cv_tri(&c[0], &c[1], &c[2], &ds, !(flags & 16));
    }
}

/* camera-facing sprite: screen-aligned rectangle at constant depth -> affine, no per-span divide */
/* sprite sheet cell for the next r_draw_sprite (objects with 'frames cols rows'); reset after each draw */
static int g_scu, g_scv, g_scw, g_sch;
#define SPX(u) ((u) >> 16 < cw ? (u) >> 16 : cw - 1)
void r_sprite_cell(int cu, int cv, int cw, int ch) { g_scu = cu; g_scv = cv; g_scw = cw; g_sch = ch; }
void r_draw_sprite(const Texture *tex, const float pos[3], float half, int flags, float bright)
{
    CV o; float iz, sx0, sy0, sx1, sy1, du_f, dv_f;
    int x0, x1, y0, y1, x, y, zz, k, add = flags & 32, mul = flags & 128, atest, du, dv, u0;
    int cu = 0, cv = 0, cw, ch;
    if (!tex) return;
    cw = tex->w; ch = tex->h;
    if (g_scw > 0) { cu = g_scu; cv = g_scv; cw = g_scw; ch = g_sch; g_scw = 0; }
    to_cam(pos[0], pos[2], pos[1], &o);
    if (o.z < g_cam.znear || o.z > g_cam.zfar) return;
    iz = 1.0f / o.z;
    sx0 = SCR_W * 0.5f + (o.x - half) * g_cam.fov_scale * iz; sx1 = SCR_W * 0.5f + (o.x + half) * g_cam.fov_scale * iz;
    sy0 = SCR_H * 0.5f - (o.y + half) * g_cam.fov_scale * iz; sy1 = SCR_H * 0.5f - (o.y - half) * g_cam.fov_scale * iz;
    if (sx1 - sx0 < 0.5f) return;
    x0 = iceil(sx0 - 0.5f); x1 = iceil(sx1 - 0.5f); y0 = iceil(sy0 - 0.5f); y1 = iceil(sy1 - 0.5f);
    if (x0 < 0) x0 = 0; if (x1 > SCR_W) x1 = SCR_W; if (y0 < 0) y0 = 0; if (y1 > SCR_H) y1 = SCR_H;
    if (x0 >= x1 || y0 >= y1) return;
    zz = (int)(iz * g_zscale);
    k = (int)(bright * 32.0f + 0.5f); if (k > 32) k = 32; if (k <= 0 && !mul) return; if (k < 0) k = 0;
    atest = tex->alpha != 0;
    du_f = cw * 65536.0f / (sx1 - sx0); dv_f = ch * 65536.0f / (sy1 - sy0);
    du = (int)du_f; dv = (int)dv_f;
    u0 = (int)((x0 + 0.5f - sx0) * du_f);
    r_stat_tris += 2;
    for (y = y0; y < y1; y++) {
        u16 *dst = g_fb + y * g_pitch; u16 *zb = g_zb + y * SCR_W;
        int v = (int)((y + 0.5f - sy0) * dv_f) >> 16, u = u0;
        const u16 *tr; const u8 *ar;
        if (v < 0) v = 0; if (v >= ch) v = ch - 1;
        v += cv;
        tr = tex->pix + (v << tex->wbits) + cu; ar = tex->alpha ? tex->alpha + (v << tex->wbits) + cu : 0;
        if (add) {
            for (x = x0; x < x1; x++, u += du) if (zz > zb[x] && (!atest || ar[SPX(u)] >= 128)) {
                u32 e = EX(tr[SPX(u)]);
                if (k < 32) e = ((e * k) >> 5) & EXM;
                e = ex_add(e, EX(dst[x])); dst[x] = UNEX(e);
            }
        } else if (mul) {
            for (x = x0; x < x1; x++, u += du) if (zz > zb[x] && (!atest || ar[SPX(u)] >= 128)) {
                u16 c = tr[SPX(u)], d0 = dst[x];
                dst[x] = (u16)(((((c >> 11) * (d0 >> 11)) >> 5) << 11) | (((((c >> 5) & 63) * ((d0 >> 5) & 63)) >> 6) << 5) | (((c & 31) * (d0 & 31)) >> 5));
            }
        } else {
            for (x = x0; x < x1; x++, u += du) if (zz > zb[x]) {
                int ti = SPX(u);
                if (!atest || ar[ti] >= 128) {
                    u32 e = EX(tr[ti]);
                    if (k < 32) e = ((e * k) >> 5) & EXM;
                    dst[x] = UNEX(e); zb[x] = (u16)zz;
                }
            }
        }
    }
}

/* particle: camera-facing quad from an atlas cell; additive (k = brightness/32) or alpha blended (tex alpha * k) */
void r_draw_particle(const Texture *tex, const float pos[3], float half, int mode, int k, int nodepth, int cu, int cv, int cw, int ch)
{
    CV o; float iz, sx0, sy0, sx1, sy1, du_f, dv_f;
    int x0, x1, y0, y1, x, y, zz, du, u0;
    if (!tex || half <= 0) return;
    to_cam(pos[0], pos[2], pos[1], &o);
    if (o.z < g_cam.znear || o.z > g_cam.zfar) return;
    iz = 1.0f / o.z;
    sx0 = SCR_W * 0.5f + (o.x - half) * g_cam.fov_scale * iz; sx1 = SCR_W * 0.5f + (o.x + half) * g_cam.fov_scale * iz;
    sy0 = SCR_H * 0.5f - (o.y + half) * g_cam.fov_scale * iz; sy1 = SCR_H * 0.5f - (o.y - half) * g_cam.fov_scale * iz;
    if (sx1 - sx0 < 0.7f) return;
    x0 = iceil(sx0 - 0.5f); x1 = iceil(sx1 - 0.5f); y0 = iceil(sy0 - 0.5f); y1 = iceil(sy1 - 0.5f);
    if (x0 < 0) x0 = 0; if (x1 > SCR_W) x1 = SCR_W; if (y0 < 0) y0 = 0; if (y1 > SCR_H) y1 = SCR_H;
    if (x0 >= x1 || y0 >= y1) return;
    zz = nodepth ? 0x7fffffff : (int)(iz * g_zscale);
    du_f = cw * 65536.0f / (sx1 - sx0); dv_f = ch / (sy1 - sy0);
    du = (int)du_f; u0 = (int)((x0 + 0.5f - sx0) * du_f);
    for (y = y0; y < y1; y++) {
        u16 *dst = g_fb + y * g_pitch; const u16 *zb = g_zb + y * SCR_W;
        int v = cv + (int)((y + 0.5f - sy0) * dv_f), u = u0;
        const u16 *tr; const u8 *ar;
        if (v >= cv + ch) v = cv + ch - 1;
        tr = tex->pix + (v << tex->wbits) + cu; ar = tex->alpha ? tex->alpha + (v << tex->wbits) + cu : 0;
        if (mode == 2) {                                   /* BLEND_FILTER: multiply, faded towards white */
            for (x = x0; x < x1; x++, u += du) if (zz > zb[x]) {
                u16 c = tr[u >> 16], d0 = dst[x];
                int r = 31 - (((31 - (c >> 11)) * k) >> 5), g = 63 - (((63 - ((c >> 5) & 63)) * k) >> 5), b = 31 - (((31 - (c & 31)) * k) >> 5);
                dst[x] = (u16)((((r * (d0 >> 11)) >> 5) << 11) | (((g * ((d0 >> 5) & 63)) >> 6) << 5) | ((b * (d0 & 31)) >> 5));
            }
        } else if (mode == 1 || !ar) {
            for (x = x0; x < x1; x++, u += du) if (zz > zb[x]) {
                u32 e = EX(tr[u >> 16]);
                if (!e) continue;
                if (k < 32) e = ((e * k) >> 5) & EXM;
                dst[x] = UNEX(ex_add(e, EX(dst[x])));
            }
        } else {
            for (x = x0; x < x1; x++, u += du) if (zz > zb[x]) {
                int a = (ar[u >> 16] * k) >> 8;          /* 0..32 */
                if (a <= 0) continue;
                dst[x] = UNEX(((EX(tr[u >> 16]) * a + EX(dst[x]) * (32 - a)) >> 5) & EXM);
            }
        }
    }
}

/* ground decal (TYPE_MARK): flat quad in the original XY plane, multiply blend */
void r_draw_mark(const Texture *tex, const float pos[3], float half, int flags, float bright)
{
    CV c[4]; DrawState ds; int k;
    static const float q[4][4] = { { -1, -1, 0, 0 }, { 1, -1, 1, 0 }, { 1, 1, 1, 1 }, { -1, 1, 0, 1 } };
    ds.tex = tex; ds.flags = flags & (32 | 128); ds.gouraud_rgb = 0;
    for (k = 0; k < 4; k++) {
        to_cam(pos[0] + q[k][0] * half, pos[2] + 1.0f, pos[1] + q[k][1] * half, &c[k]);
        c[k].u = q[k][2]; c[k].v = q[k][3]; c[k].s = 255 * bright; c[k].r = c[k].g = c[k].b = 255 * bright; c[k].f = 0;
    }
    draw_cv_tri(&c[0], &c[1], &c[2], &ds, 0);
    draw_cv_tri(&c[0], &c[2], &c[3], &ds, 0);
}

/* SPDX-License-Identifier: GPL-3.0-or-later
   Air Strike 3D native port for S60v3 FP2 - Copyright (C) 2026 dafidzparkerz
   This program is free software under the GNU GPL v3 or later; see LICENSE. */
/* Entity system + RCSL builtins for the Air Strike 3D port.
 * Behaviour follows AirStrike3D.exe where it was reverse-engineered (addresses noted). */
#include "ents.h"
#include "snd.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>

Ent g_ents[MAX_ENTS];
Model *g_models; int g_nmodels;
ObjDef *g_defs; int g_ndefs;
Weapon *g_wpns; int g_nwpns;
Texture *g_otex; int g_notex;
int g_player = -1;
float g_frametime;
static const World *g_world;

/* ------------------------------------------------------------------ globals */
typedef struct { char name[24]; u32 cell; } GVar;
static GVar g_gv[64]; static int g_ngv;
static u32 g_camblk;                     /* camera struct (orig 0x1ecb9f4) */
static u32 c_frametime, c_self, c_other, c_cbmsg, c_cbp1, c_cbp2, c_player, c_action, c_scores, c_lives,
           c_speedfactor, c_weapon, c_mappos, c_waterlevel, c_camera, c_counter2;

u32 vm_global_cell(const char *name)
{
    int i;
    for (i = 0; i < g_ngv; i++) if (!strcmp(g_gv[i].name, name)) return g_gv[i].cell;
    if (g_ngv >= 64) return ARENA_CELLS - 3;
    strncpy(g_gv[g_ngv].name, name, 23);
    g_gv[g_ngv].cell = vm_alloc(1);
    return g_gv[g_ngv++].cell;
}

static void globals_init(void)
{
    if (g_camblk) return;                     /* globals survive mission changes (score, lives...) */
    c_frametime = vm_global_cell("frametime"); c_self = vm_global_cell("self"); c_other = vm_global_cell("other");
    c_cbmsg = vm_global_cell("cb_msg"); c_cbp1 = vm_global_cell("cb_parm1"); c_cbp2 = vm_global_cell("cb_parm2");
    c_player = vm_global_cell("player"); c_action = vm_global_cell("p_action"); c_scores = vm_global_cell("p_scores");
    c_lives = vm_global_cell("p_lives"); c_speedfactor = vm_global_cell("p_speedfactor"); c_weapon = vm_global_cell("p_weapon");
    c_mappos = vm_global_cell("g_map_pos"); c_waterlevel = vm_global_cell("l_waterlevel"); c_camera = vm_global_cell("camera");
    c_counter2 = vm_global_cell("p_counter2");
    g_camblk = vm_alloc(16);
    AU(c_camera) = g_camblk;
    AF(g_camblk + 0) = 640; AF(g_camblk + 3) = -45;
    AF(g_camblk + 7) = 42;                        /* scroll speed (0x1ecba10) */
    AF(g_camblk + 9) = 1;                         /* speed factor (0x1ecba18) */
    AF(c_speedfactor) = 1; AF(c_lives) = 3;
}

/* ------------------------------------------------------------------ loading */
typedef struct { const u8 *p; } Rd;
static u32 r32(Rd *r) { u32 v; memcpy(&v, r->p, 4); r->p += 4; return v; }
static u16 r16(Rd *r) { u16 v; memcpy(&v, r->p, 2); r->p += 2; return v; }
static float rf(Rd *r) { float v; memcpy(&v, r->p, 4); r->p += 4; return v; }
static void *rtake(Rd *r, size_t n) { void *m = malloc(n ? n : 1); memcpy(m, r->p, n); r->p += n; return m; }
static int log2i(int v) { int b = 0; while ((1 << b) < v) b++; return b; }

typedef struct { s16 def, item; float x, y, ang; int npath; float *path; int spawned; } Inst;
/* particle system definition (particles/ *.ps) */
typedef struct {
    s16 tex; u8 cols, rows, blend, once, anim, coords, nodepth, dmgtype;
    float rate, life, off[6], isize[2], frame[2], color[4], vel[6], dsize, fade, accel[3], dmg, dmgr;   /* 29 floats */
} PSDef;
static PSDef *g_ps; static int g_nps;
typedef struct { float p[3], v[3], age, life, size; s16 ps, frame; u8 from_player; } Particle;
#ifdef __SYMBIAN32__
#define MAX_PART 300
static const float g_ps_density = 0.5f;      /* E72: half the particles of the PC version */
#else
#define MAX_PART 900
static const float g_ps_density = 1.0f;
#endif
static Particle g_part[MAX_PART]; static int g_npart;
static Inst *g_inst; static int g_ninst;

int objs_load(const char *path, const World *w)
{
    size_t sz; int i, j;
    Rd r;
    u8 *d = (u8 *)hb_readfile(path, &sz);
    if (!d || memcmp(d, "AWO1", 4)) return -1;
    g_world = w;
    r.p = d + 4;
    g_notex = (int)r32(&r); g_otex = (Texture *)calloc(g_notex + 1, sizeof(Texture));
    for (i = 0; i < g_notex; i++) {
        Texture *t = &g_otex[i]; u16 tw = r16(&r), th = r16(&r);
        t->w = tw; t->h = th; t->has_alpha = r.p[0]; r.p += 4;
        t->wbits = log2i(tw); t->hbits = log2i(th);
        t->pix = (u16 *)rtake(&r, 2 * tw * th);
        t->alpha = t->has_alpha ? (u8 *)rtake(&r, tw * th) : 0;
        if ((r.p - d) & 1) r.p++;
    }
    while ((r.p - d) & 3) r.p++;
    g_nmodels = (int)r32(&r); g_models = (Model *)calloc(g_nmodels + 1, sizeof(Model));
    for (i = 0; i < g_nmodels; i++) {
        Model *m = &g_models[i];
        m->tex = (s16)r16(&r); r16(&r);
        m->nverts = (int)r32(&r); m->v = (MVert *)rtake(&r, m->nverts * sizeof(MVert));
        m->radius = rf(&r); m->ntags = (int)r32(&r);
        for (j = 0; j < m->nverts; j++) { float q = m->v[j].x * m->v[j].x + m->v[j].y * m->v[j].y + m->v[j].z * m->v[j].z; if (q > m->brad) m->brad = q; }
        m->brad = (float)sqrt(m->brad) + 1.0f;
        m->tags = (MTag *)calloc(m->ntags + 1, sizeof(MTag));
        for (j = 0; j < m->ntags; j++) {
            int k;
            memcpy(m->tags[j].name, r.p, 32); r.p += 32;
            for (k = 0; k < 3; k++) m->tags[j].pos[k] = rf(&r);
            for (k = 0; k < 3; k++) m->tags[j].dir[k] = rf(&r);
        }
    }
    g_ndefs = (int)r32(&r); g_defs = (ObjDef *)calloc(g_ndefs + 1, sizeof(ObjDef));
    for (i = 0; i < g_ndefs; i++) {
        ObjDef *o = &g_defs[i];
        memcpy(o->name, r.p, 32); r.p += 32;
        o->model = (s16)r16(&r); o->sprite = (s16)r16(&r); o->script = (s16)r16(&r);
        o->flags = r.p[0]; o->rflags = r.p[1]; o->blend = r.p[2]; o->touch = r.p[3]; o->type = r.p[4]; o->kind = r.p[5]; r.p += 6;
        o->nattach = r16(&r);
        o->health = rf(&r); o->score = rf(&r); o->damage = rf(&r); o->light = rf(&r);
        for (j = 0; j < 4; j++) o->mn[j] = rf(&r);
        for (j = 0; j < 4; j++) o->mx[j] = rf(&r);
        o->ps = -1;
        o->attach = calloc(o->nattach + 1, sizeof(*o->attach));
        for (j = 0; j < o->nattach; j++) {
            o->attach[j].def = (s16)r16(&r); o->attach[j].fl = r16(&r);
            memcpy(o->attach[j].id, r.p, 32); r.p += 32;
            memcpy(o->attach[j].tag, r.p, 32); r.p += 32;
        }
    }
    g_nwpns = (int)r32(&r); g_wpns = (Weapon *)calloc(g_nwpns + 1, sizeof(Weapon));
    for (i = 0; i < g_nwpns; i++) {
        memcpy(g_wpns[i].name, r.p, 32); r.p += 32;
        g_wpns[i].missile = (s16)r16(&r); g_wpns[i].flash = (s16)r16(&r); g_wpns[i].speed = rf(&r);
    }
    globals_init();
    g_nscripts = (int)r32(&r); g_scripts = (Script *)calloc(g_nscripts + 1, sizeof(Script));
    for (i = 0; i < g_nscripts; i++) {
        char name[64]; u32 n;
        memcpy(name, r.p, 64); r.p += 64; n = r32(&r);
        if (n) vm_load_script(&g_scripts[i], r.p, (int)n, name);
        r.p += n;
        while ((r.p - d) & 3) r.p++;
    }
    g_ninst = (int)r32(&r); g_inst = (Inst *)calloc(g_ninst + 1, sizeof(Inst));
    for (i = 0; i < g_ninst; i++) {
        Inst *n = &g_inst[i];
        n->def = (s16)r16(&r); n->item = (s16)r16(&r);
        n->x = rf(&r); n->y = rf(&r); n->ang = rf(&r); rf(&r);
        n->npath = (int)r32(&r);
        n->path = (float *)rtake(&r, n->npath * 8 * 4);
    }
    /* optional particle systems (tools/convert_objs.py 'PSYS') */
    g_nps = 0;
    if ((size_t)(r.p - d) + 8 <= sz && !memcmp(r.p, "PSYS", 4)) {
        r.p += 4; g_nps = (int)r32(&r);
        g_ps = (PSDef *)calloc(g_nps + 1, sizeof(PSDef));
        for (i = 0; i < g_nps; i++) {
            PSDef *q = &g_ps[i]; s16 di = (s16)r16(&r);
            q->tex = (s16)r16(&r);
            q->cols = r.p[0]; q->rows = r.p[1]; q->blend = r.p[2]; q->once = r.p[3]; q->anim = r.p[4]; q->coords = r.p[5]; q->nodepth = r.p[6]; q->dmgtype = r.p[7]; r.p += 8;
            memcpy(&q->rate, r.p, 29 * 4); r.p += 29 * 4;
            if (q->cols < 1) q->cols = 1; if (q->rows < 1) q->rows = 1;
            if (di >= 0 && di < g_ndefs) g_defs[di].ps = (s16)i;
        }
    }
    /* optional sprite sheets ('FRMS') */
    if ((size_t)(r.p - d) + 8 <= sz && !memcmp(r.p, "FRMS", 4)) {
        int n;
        r.p += 4; n = (int)r32(&r);
        for (i = 0; i < n && (size_t)(r.p - d) + 4 <= sz; i++) {
            s16 di = (s16)r16(&r); u8 c = r.p[0], rr = r.p[1]; r.p += 2;
            if (di >= 0 && di < g_ndefs) { g_defs[di].fcols = c; g_defs[di].frows = rr; }
        }
    }
    free(d);
    return 0;
}

/* drop everything loaded by objs_load (mission change) */
void objs_free(void)
{
    int i;
    snd_stop_all();
    for (i = 0; i < MAX_ENTS; i++) if (g_ents[i].used) { free(g_ents[i].path); g_ents[i].path = 0; g_ents[i].used = 0; }
    g_player = -1;
    for (i = 0; i < g_notex; i++) { free(g_otex[i].pix); free(g_otex[i].alpha); }
    for (i = 0; i < g_nmodels; i++) { free(g_models[i].v); free(g_models[i].tags); }
    for (i = 0; i < g_ndefs; i++) free(g_defs[i].attach);
    for (i = 0; i < g_nscripts; i++) { Script *sc = &g_scripts[i]; free(sc->defcell); free(sc->funcidx); free(sc->data); free(sc->strg); free(sc->code); }
    for (i = 0; i < g_ninst; i++) free(g_inst[i].path);
    free(g_otex); free(g_models); free(g_defs); free(g_wpns); free(g_scripts); free(g_inst); free(g_ps);
    g_ps = 0; g_nps = 0; g_npart = 0;
    g_otex = 0; g_models = 0; g_defs = 0; g_wpns = 0; g_scripts = 0; g_inst = 0;
    g_notex = g_nmodels = g_ndefs = g_nwpns = g_nscripts = g_ninst = 0;
}

int def_find(const char *name)
{
    int i;
    for (i = 0; i < g_ndefs; i++) if (!strcmp(g_defs[i].name, name)) return i;
    return -1;
}
static int wpn_find(const char *name)
{
    int i;
    for (i = 0; i < g_nwpns; i++) if (!strcmp(g_wpns[i].name, name)) return i;
    return -1;
}
static int script_find(const char *frag)
{
    int i;
    for (i = 0; i < g_nscripts; i++) if (strstr(g_scripts[i].path, frag)) return i;
    return -1;
}

/* ------------------------------------------------------------------ entities */
static int blk2ent(u32 blk)
{
    int e;
    if (!blk) return -1;
    e = (int)AF(blk + F_REF) - 1;
    if (e < 0 || e >= MAX_ENTS || !g_ents[e].used || g_ents[e].blk != blk) return -1;
    return e;
}

static int tag_find(const Model *m, const char *name, int *out)
{
    int i;
    for (i = 0; m && i < m->ntags; i++) if (!strcmp(m->tags[i].name, name)) { *out = i; return 1; }
    return 0;
}

static void ent_axes(int e, float m[3][3]);
static void tag_world(int e, int tag, float out[3])
{
    const ObjDef *o = &g_defs[g_ents[e].def];
    const Model *md = o->model >= 0 ? &g_models[o->model] : 0;
    float r[3][3], p[3] = { 0, 0, 0 };
    int k;
    if (md && tag >= 0 && tag < md->ntags) { p[0] = md->tags[tag].pos[0]; p[1] = md->tags[tag].pos[1]; p[2] = md->tags[tag].pos[2]; }
    ent_axes(e, r);
    for (k = 0; k < 3; k++) out[k] = EF(e, F_ORG + k) + r[k][0] * p[0] + r[k][1] * p[1] + r[k][2] * p[2];
}

static u32 g_slotbase;            /* MAX_ENTS fixed slots: block + thread memory, allocated once */

int ent_spawn(int def, const float org[3], int run_init)
{
    int e, i;
    const ObjDef *o;
    if (def < 0 || def >= g_ndefs) return -1;
    for (e = 0; e < MAX_ENTS; e++) if (!g_ents[e].used) break;
    if (e == MAX_ENTS) return -1;
    o = &g_defs[def];
#ifndef __SYMBIAN32__
    if (getenv("AS_TDEF") && strstr(o->name, getenv("AS_TDEF"))) printf("SPAWN %s (slot %d) at %.0f,%.0f scroll %.0f script %d\n", o->name, e, org[0], org[1], g_scroll, o->script);
#endif
    memset(&g_ents[e], 0, sizeof(Ent));
    g_ents[e].used = 1; g_ents[e].def = def; g_ents[e].active = 1; g_ents[e].parent = -1; g_ents[e].tag = -1; g_ents[e].item = -1; g_ents[e].loopsnd = -1;
    if (!g_slotbase) g_slotbase = vm_alloc(MAX_ENTS * SLOT_CELLS);
    g_ents[e].blk = g_slotbase + e * SLOT_CELLS;
    memset(&g_arena[g_ents[e].blk], 0, ENT_CELLS * 4);
    EF(e, F_REF) = (float)(e + 1);
    if (org) for (i = 0; i < 3; i++) { EF(e, F_ORG + i) = org[i]; EF(e, F_START + i) = org[i]; }
    EF(e, F_HEALTH) = o->health; EF(e, F_DAMAGE) = o->damage; EF(e, F_SCORE) = o->score;
    EF(e, F_TYPE) = o->kind & 1 ? 2.0f : 0.0f;
    vm_thread_init(&g_ents[e].th, o->script, g_ents[e].blk + ENT_CELLS, THREAD_CELLS);
    /* attachments (0x406230 attaches children described by "attach") */
    for (i = 0; i < o->nattach; i++) {
        int c = ent_spawn(o->attach[i].def, org, 0), t = -1;
        if (c < 0) continue;
        g_ents[c].parent = e;
        if (o->model >= 0) tag_find(&g_models[o->model], o->attach[i].tag, &t);
        g_ents[c].tag = t;
        strncpy(g_ents[c].attach_id, o->attach[i].id, 31);
        if (o->attach[i].fl & 2) g_ents[c].active = 0;           /* night-only lights */
    }
    if (run_init) {
        u32 save = AU(c_self);
        for (i = 0; i < MAX_ENTS; i++)
            if (g_ents[i].used && (i == e || g_ents[i].parent == e)) {
                AU(c_self) = g_ents[i].blk;
                vm_run_event(&g_ents[i].th, 1);
            }
        AU(c_self) = save;
    }
    return e;
}

void ent_remove(int e)
{
    int i;
    if (e < 0 || !g_ents[e].used) return;
    if (g_ents[e].loopsnd >= 0) { snd_stop(g_ents[e].loopsnd); g_ents[e].loopsnd = -1; }
#ifndef __SYMBIAN32__
    if (getenv("AS_TDEF") && strstr(g_defs[g_ents[e].def].name, getenv("AS_TDEF"))) printf("REMOVE %s at %.0f,%.0f scroll %.0f dead %.0f hp %.0f by %s stage %d\n", g_defs[g_ents[e].def].name, EF(e, F_ORG), EF(e, F_ORG + 1), g_scroll, EF(e, F_DEAD), EF(e, F_HEALTH), g_cur && g_cur->script >= 0 ? g_scripts[g_cur->script].path : "-", g_trace.stage);
#endif
    g_ents[e].used = 0;
    free(g_ents[e].path); g_ents[e].path = 0;
    for (i = 0; i < MAX_ENTS; i++) if (g_ents[i].used && g_ents[i].parent == e) ent_remove(i);
    if (e == g_player) g_player = -1;
}

static void ent_axes(int e, float m[3][3])
{
    /* original Z-up angles in degrees: [0] about X (pitch), [1] about Y (roll), [2] about Z (yaw) */
    float ax = EF(e, F_ANG) * 0.0174533f, ay = EF(e, F_ANG + 1) * 0.0174533f, az = EF(e, F_ANG + 2) * 0.0174533f;
    float cx = (float)cos(ax), sx = (float)sin(ax), cy = (float)cos(ay), sy = (float)sin(ay), cz = (float)cos(az), sz = (float)sin(az);
    /* R = Rz * Rx * Ry */
    m[0][0] = cz * cy - sz * sx * sy; m[0][1] = -sz * cx; m[0][2] = cz * sy + sz * sx * cy;
    m[1][0] = sz * cy + cz * sx * sy; m[1][1] = cz * cx;  m[1][2] = sz * sy - cz * sx * cy;
    m[2][0] = -cx * sy;               m[2][1] = sx;       m[2][2] = cx * cy;
}

/* ------------------------------------------------------------------ damage (0x405e30) */
static void ent_damage(int e, float amount, int attacker_player)
{
    if (e < 0 || !g_ents[e].used) return;
    if (EF(e, F_HEALTH) == 0 && g_defs[g_ents[e].def].health == 0) return;
    if (EF(e, F_DEAD) != 0) return;
    if (g_ents[e].nodamage) return;
    EF(e, F_HEALTH) -= amount;
    if (EF(e, F_HEALTH) == 0) EF(e, F_HEALTH) = -0.01f;   /* scripts test "health >= 0" for alive; the exe dies at <= 0 */
    {
        u32 save = AU(c_self);
        float sc = EF(e, F_SCORE), hp = EF(e, F_HEALTH);
        AU(c_self) = g_ents[e].blk;
        vm_run_event(&g_ents[e].th, 2);
        AU(c_self) = save;
        if (!g_ents[e].used) {                   /* the script removed itself (boss parts): the exe still scores it */
            if (hp <= 0 && attacker_player) AF(c_scores) += sc;
            return;
        }
    }
    if (EF(e, F_HEALTH) <= 0 && EF(e, F_DEAD) == 0) {
        float o[3];
        EF(e, F_DEAD) = 1.0f;
        o[0] = EF(e, F_ORG); o[1] = EF(e, F_ORG + 1); o[2] = EF(e, F_ORG + 2);
        if (g_ents[e].item >= 0) { ent_spawn(g_ents[e].item, o, 1); g_ents[e].item = -1; }
        if (attacker_player) AF(c_scores) += EF(e, F_SCORE);
        if (g_defs[g_ents[e].def].script < 0) ent_remove(e);
    }
}

static int is_target(int i);
/* ------------------------------------------------------------------ builtins */
#define ARG(i) AF(args + (i))
#define ARGP(i) AU(args + (i))
static void ret(float v) { g_retval = v; }
static int self_ent(void) { return blk2ent(AU(c_self)); }
static float frand(void) { return (float)(rand() & 0x7fff) / 32767.0f; }

static void b_random(u32 args) { (void)args; ret(frand()); }
static void b_crandom(u32 args) { (void)args; ret((frand() - 0.5f) * 2); }
static void b_sin(u32 args) { ret((float)sin(ARG(0) * 0.0174533f)); }
static void b_cos(u32 args) { ret((float)cos(ARG(0) * 0.0174533f)); }
static void b_tan(u32 args) { ret((float)tan(ARG(0) * 0.0174533f)); }
static void b_atan(u32 args) { ret((float)atan(ARG(0) * 0.0174533f)); }
static void b_abs(u32 args) { ret((float)fabs(ARG(0))); }
static void b_min(u32 args) { ret(ARG(0) < ARG(1) ? ARG(0) : ARG(1)); }
static void b_max(u32 args) { ret(ARG(0) > ARG(1) ? ARG(0) : ARG(1)); }
static void b_lerp(u32 args) { ret(ARG(1) + (ARG(2) - ARG(1)) * ARG(0)); }
static void b_vec_copy(u32 args) { u32 s = ARGP(0), d = ARGP(1); AF(d) = AF(s); AF(d + 1) = AF(s + 1); AF(d + 2) = AF(s + 2); }
static void b_vec_add(u32 args) { u32 a = ARGP(0), b = ARGP(1), o = ARGP(2); int k; for (k = 0; k < 3; k++) AF(o + k) = AF(a + k) + AF(b + k); }
static void b_vec_sub(u32 args) { u32 a = ARGP(0), b = ARGP(1), o = ARGP(2); int k; for (k = 0; k < 3; k++) AF(o + k) = AF(a + k) - AF(b + k); }
static void b_vec_ma(u32 args) { u32 a = ARGP(0), b = ARGP(2), o = ARGP(3); float s = ARG(1); int k; for (k = 0; k < 3; k++) AF(o + k) = AF(a + k) + s * AF(b + k); }
static float vlen3(u32 v) { return (float)sqrt(AF(v) * AF(v) + AF(v + 1) * AF(v + 1) + AF(v + 2) * AF(v + 2)); }
static void b_vec_length(u32 args) { ret(vlen3(ARGP(0))); }
static void b_vec_norm(u32 args) { u32 v = ARGP(0); float l = vlen3(v); if (l > 0) { AF(v) /= l; AF(v + 1) /= l; AF(v + 2) /= l; } ret(l); }
static void b_vec_scale(u32 args) { u32 v = ARGP(0); float s = ARG(1); AF(v) *= s; AF(v + 1) *= s; AF(v + 2) *= s; }
static void b_vec_setlen(u32 args) { u32 v = ARGP(0); float l = vlen3(v), s = l > 0 ? ARG(1) / l : 0; AF(v) *= s; AF(v + 1) *= s; AF(v + 2) *= s; }
static void b_vec_toyaw(u32 args)
{
    u32 v = ARGP(0);
    float yaw;
    if (AF(v) == 0 && AF(v + 1) == 0) yaw = 0;
    else yaw = (float)(atan2(AF(v + 1), AF(v)) * 57.29578) - 90.0f;
    ret(yaw);
}
static void b_vec_toangles(u32 args)
{
    u32 v = ARGP(0), o = ARGP(1);
    float x = AF(v), y = AF(v + 1), z = AF(v + 2), h = (float)sqrt(x * x + y * y);
    AF(o) = (float)(atan2(z, h) * 57.29578); AF(o + 1) = 0;
    AF(o + 2) = (x == 0 && y == 0) ? 0 : (float)(atan2(y, x) * 57.29578) - 90.0f;
}
static void b_move(u32 args) { int s = self_ent(); u32 v = ARGP(0); if (s < 0) return; EF(s, F_ORG) += g_frametime * AF(v); EF(s, F_ORG + 1) += g_frametime * AF(v + 1); EF(s, F_ORG + 2) += g_frametime * AF(v + 2); }
static void b_movex(u32 args) { int s = self_ent(); if (s >= 0) EF(s, F_ORG) += g_frametime * ARG(0); }
static void b_movey(u32 args) { int s = self_ent(); if (s >= 0) EF(s, F_ORG + 1) += g_frametime * ARG(0); }
static void b_movez(u32 args) { int s = self_ent(); if (s >= 0) EF(s, F_ORG + 2) += g_frametime * ARG(0); }
static void b_rotate(u32 args) { int s = self_ent(); u32 v = ARGP(0); if (s < 0) return; EF(s, F_ANG) += g_frametime * AF(v); EF(s, F_ANG + 1) += g_frametime * AF(v + 1); EF(s, F_ANG + 2) += g_frametime * AF(v + 2); }
static void b_rotatex(u32 args) { int s = self_ent(); if (s >= 0) EF(s, F_ANG) += g_frametime * ARG(0); }
static void b_rotatey(u32 args) { int s = self_ent(); if (s >= 0) EF(s, F_ANG + 1) += g_frametime * ARG(0); }
static void b_rotatez(u32 args) { int s = self_ent(); if (s >= 0) EF(s, F_ANG + 2) += g_frametime * ARG(0); }
static void b_sleep(u32 args) { (void)args; g_done = 0; }
static void b_TerrainHeight(u32 args)
{
    float h = g_world ? world_height(g_world, ARG(0), ARG(1)) : 0;
    ret(h);
}
static void b_create(u32 args)
{
    const char *name = vm_str(ARGP(0));
    int d = def_find(name), e, s = self_ent();
    float o[3];
    u32 p = ARGP(1);
#ifndef __SYMBIAN32__
    if (getenv("AS_TDEF") && strstr(name, getenv("AS_TDEF"))) printf("CREATE '%s' def %d from %s\n", name, d, s >= 0 ? g_defs[g_ents[s].def].name : "-");
#endif
    if (d < 0) { ret(0); return; }
    o[0] = AF(p); o[1] = AF(p + 1); o[2] = AF(p + 2);
    e = ent_spawn(d, o, 0);
    if (e < 0) { g_retval = 0; return; }
    if (s >= 0) { EF(e, F_ANG) = EF(s, F_ANG); EF(e, F_ANG + 1) = EF(s, F_ANG + 1); EF(e, F_ANG + 2) = EF(s, F_ANG + 2); }
    {   /* run init for the new entity and its attachments, restoring the caller's context */
        u32 save = AU(c_self); int i;
        for (i = 0; i < MAX_ENTS; i++)
            if (g_ents[i].used && (i == e || g_ents[i].parent == e)) { AU(c_self) = g_ents[i].blk; vm_run_event(&g_ents[i].th, 1); }
        AU(c_self) = save;
    }
    RETBITS = g_ents[e].used ? g_ents[e].blk : 0;
}
static void b_remove(u32 args) { ent_remove(blk2ent(ARGP(0))); }
static void b_getentity(u32 args) { (void)args; RETBITS = 0; }
static void set_active(u32 parent, const char *id, int on)
{
    int p = blk2ent(parent), i;
    for (i = 0; i < MAX_ENTS; i++)
        if (g_ents[i].used && g_ents[i].parent == p && !strcmp(g_ents[i].attach_id, id)) g_ents[i].active = on;
}
static void b_AttachActivate(u32 args) { set_active(AU(c_self), vm_str(ARGP(0)), 1); }
static void b_AttachDeactivate(u32 args) { set_active(AU(c_self), vm_str(ARGP(0)), 0); }
static void b_activate(u32 args) { int e = blk2ent(ARGP(0)); if (e >= 0) g_ents[e].active = 1; }
static void b_deactivate(u32 args) { int e = blk2ent(ARGP(0)); if (e >= 0) g_ents[e].active = 0; }
static void b_AttachEntity(u32 args)
{   /* AttachEntity(ent, parent, tagname?, ?) : stick ent to parent's origin */
    int e = blk2ent(ARGP(0)), p = blk2ent(ARGP(1));
    if (e >= 0 && p >= 0) { g_ents[e].parent = p; g_ents[e].tag = -1; }
}
static void do_callback(int e, float msg, float p1, float p2)
{
    u32 ss = AU(c_self);
    if (e < 0) return;
#ifndef __SYMBIAN32__
    if (getenv("AS_TDEF") && strstr(g_defs[g_ents[e].def].name, getenv("AS_TDEF"))) printf("CALLBACK -> %s msg %.0f\n", g_defs[g_ents[e].def].name, msg);
#endif
    AF(c_cbmsg) = msg; AF(c_cbp1) = p1; AF(c_cbp2) = p2;
    AU(c_self) = g_ents[e].blk;
    vm_run_event(&g_ents[e].th, 4);
    AU(c_self) = ss;
}
static void b_callback(u32 args) { do_callback(blk2ent(ARGP(0)), ARG(1), ARG(2), ARG(3)); }
static void b_AttachCallback(u32 args)
{
    int p = self_ent(), i;
    const char *id = vm_str(ARGP(0));
    for (i = 0; i < MAX_ENTS; i++)
        if (g_ents[i].used && g_ents[i].parent == p && !strcmp(g_ents[i].attach_id, id)) do_callback(i, ARG(1), ARG(2), ARG(3));
}
static void b_ParentCallback(u32 args) { int s = self_ent(); if (s >= 0) do_callback(g_ents[s].parent, ARG(0), ARG(1), ARG(2)); }

/* ---- sounds: StartSound 0x41c230 / StartLoopingSound 0x41c2b0 / StopLoopingSound 0x41c280.
   The exe plays a BASS sample at the entity (3D when enabled); here: volume from the distance to the
   middle of the view, pan from x relative to the camera. */
extern float g_camx;
static void snd_pos(int e, int *vol, int *pan)
{
    float dx = 0, dy = 0, d;
    if (e >= 0) { dx = EF(e, F_ORG) - g_camx; dy = EF(e, F_ORG + 1) - (g_scroll + 170.0f); }
    d = (float)sqrt(dx * dx + dy * dy);
    *vol = d < 520 ? 256 : d > 1100 ? 0 : (int)(256 * (1100 - d) / 580);   /* everything on screen at full volume */
    *pan = (int)(dx * 0.9f);
}
static int owner_is_player(int i);
static int sound_arg(u32 args) { return snd_find(vm_str(ARGP(0))); }
static void b_StartSound(u32 args)
{
    int s = self_ent(), vol, pan;
    snd_pos(s, &vol, &pan);
    if (s >= 0 && owner_is_player(s)) vol = vol * 90 >> 8;    /* own guns fire many times a second: keep them under the explosions */
    snd_play(sound_arg(args), vol, pan, 0);
}
static void b_StopLoopingSound(u32 args)
{
    int s = self_ent(); (void)args;
    if (s >= 0 && g_ents[s].loopsnd >= 0) { snd_stop(g_ents[s].loopsnd); g_ents[s].loopsnd = -1; }
}
static void b_StartLoopingSound(u32 args)
{
    int s = self_ent(), vol, pan;
    if (s < 0) return;
    b_StopLoopingSound(args);
    snd_pos(s, &vol, &pan);
    g_ents[s].loopsnd = snd_play(sound_arg(args), vol < 16 ? 16 : vol, pan, 1);
}
void ents_sound_update(void)
{
    int i, vol, pan;
    for (i = 0; i < MAX_ENTS; i++) if (g_ents[i].used && g_ents[i].loopsnd >= 0) { snd_pos(i, &vol, &pan); snd_set(g_ents[i].loopsnd, vol, pan); }
}
void ents_play_sound(const char *name, float x, float y)
{
    float dx = x - g_camx; (void)y;
    snd_play(snd_find(name), 256, (int)(dx * 0.9f), 0);
}

/* Shoot(weapon, tag, dir) - 0x41b850 */
int g_dbg_shoot, g_dbg_shoot_ok;
/* how far ahead of the scroll position things are really visible: the fog start of the mission
   (eye-space depth -> ground distance for the 45 degree camera at height 270) plus a small margin.
   Enemies further away neither shoot nor can be hit, so every fight happens on screen. */
static float view_far(void)
{
    float fs = g_world && g_world->fog[3] > 0 ? g_world->fog[3] : 700.0f, fe = g_world && g_world->fog[4] > fs ? g_world->fog[4] : fs + 250.0f;
    return (fs + 0.15f * (fe - fs)) / 0.70711f - 270.0f + 30.0f;     /* fog about 15% there */
}
static int in_view(int i) { return EF(i, F_ORG + 1) < g_scroll + view_far(); }
static int owner_is_player(int i);
static void b_Shoot(u32 args)
{
    int s = self_ent(), w, d, e, t = -1, k;
    float org[3], dir[3], l;
    u32 dv = ARGP(2);
    g_dbg_shoot++;
    if (s < 0) return;
    if (!in_view(s) && !owner_is_player(s)) return;      /* hidden in the fog: hold fire */
    w = wpn_find(vm_str(ARGP(0)));
#ifndef __SYMBIAN32__
    if (w < 0) { static char last[64]; if (strcmp(last, vm_str(ARGP(0)))) { strncpy(last, vm_str(ARGP(0)), 63); printf("MISSING WEAPON %s (%s)\n", last, g_defs[g_ents[s].def].name); } }
#endif
    if (w < 0) return;
    if (s == g_player) g_dbg_shoot_ok++;
    if (g_defs[g_ents[s].def].model >= 0) tag_find(&g_models[g_defs[g_ents[s].def].model], vm_str(ARGP(1)), &t);
    tag_world(s, t, org);
    d = g_wpns[w].missile;
    e = ent_spawn(d, org, 0);
    if (e < 0) return;
    /* direction is a world-space vector, copied verbatim (0x41b912) */
    for (k = 0; k < 3; k++) dir[k] = AF(dv + k);
    l = (float)sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    if (l > 0) for (k = 0; k < 3; k++) dir[k] /= l;
    for (k = 0; k < 3; k++) EF(e, F_VEL + k) = dir[k] * g_wpns[w].speed;
    EF(e, F_ANG + 2) = (dir[0] == 0 && dir[1] == 0) ? 0 : (float)(atan2(dir[1], dir[0]) * 57.29578) - 90.0f;
    EF(e, F_ANG) = (float)(atan2(dir[2], sqrt(dir[0] * dir[0] + dir[1] * dir[1])) * 57.29578);
    EF(e, F_TYPE) = s == g_player ? 4.0f : 3.0f;                 /* 0x41b8d8: player shots are type 4 */
    {
        u32 save = AU(c_self); int i;
        for (i = 0; i < MAX_ENTS; i++)
            if (g_ents[i].used && (i == e || g_ents[i].parent == e)) { AU(c_self) = g_ents[i].blk; vm_run_event(&g_ents[i].th, 1); }
        AU(c_self) = save;
    }
    if (g_wpns[w].flash >= 0) {
        int f = ent_spawn(g_wpns[w].flash, org, 1);
        if (f >= 0) { g_ents[f].parent = s; g_ents[f].tag = t; }
    }
}
static void b_Damage(u32 args)
{
    int e = blk2ent(ARGP(0)), s = self_ent();
    int from_player = s >= 0 && (s == g_player || EF(s, F_TYPE) == 4.0f);
    ent_damage(e, ARG(1), from_player);
}
static void b_RadialDamage(u32 args)
{   /* RadialDamage(origin, radius, damage): damage enemies (or player) inside radius */
    u32 o = ARGP(0); float r = ARG(1), dmg = ARG(2); int i, s = self_ent();
    for (i = 0; i < MAX_ENTS; i++) {
        float dx, dy;
        if (!g_ents[i].used || i == s || EF(i, F_HEALTH) <= 0 || !is_target(i) || !in_view(i)) continue;
        dx = EF(i, F_ORG) - AF(o); dy = EF(i, F_ORG + 1) - AF(o + 1);
        if (dx * dx + dy * dy < r * r) ent_damage(i, dmg, s >= 0 && EF(s, F_TYPE) == 4.0f);
    }
}
static float angdiff(float a) { while (a > 180) a -= 360; while (a < -180) a += 360; return a; }
/* RotateTo(target, flag): turn yaw toward target with speed self[24] deg/s; latent */
static void b_RotateTo(u32 args)
{
    int s = self_ent(); u32 tgt = ARGP(0);
    float dx, dy, want, d, step;
    g_done = 0;
    if (s < 0 || !tgt) return;
    dx = AF(tgt + F_ORG) - EF(s, F_ORG); dy = AF(tgt + F_ORG + 1) - EF(s, F_ORG + 1);
    want = (float)(atan2(dy, dx) * 57.29578) - 90.0f;
    d = angdiff(want - EF(s, F_ANG + 2));
    step = EF(s, F_TURN) * g_frametime;
    if (fabs(d) <= step || step <= 0) { EF(s, F_ANG + 2) += step <= 0 ? 0 : d; g_done = 1; }
    else EF(s, F_ANG + 2) += d > 0 ? step : -step;
}
static void b_RotateToClamp(u32 args) { b_RotateTo(args); }
static void b_MoveToNextWP(u32 args)
{   /* follow the map waypoint path at speed self[23]; latent, done when the last point is reached */
    int s = self_ent(); Ent *E; float *p, dx, dy, dist, sp;
    (void)args;
    g_done = 0;
    if (s < 0) return;
    E = &g_ents[s];
    if (!E->path || E->wp >= E->npath) {         /* path finished: 0x405de0 deactivates the entity and its children */
        int k;
        g_done = 1;
        if (E->path) { E->active = 0; for (k = 0; k < MAX_ENTS; k++) if (g_ents[k].used && g_ents[k].parent == s) g_ents[k].active = 0; }
        return;
    }
    p = E->path + 8 * E->wp;
    dx = p[0] - EF(s, F_ORG); dy = p[1] - EF(s, F_ORG + 1);
    dist = (float)sqrt(dx * dx + dy * dy);
    sp = EF(s, F_23) > 0 ? EF(s, F_23) : 60.0f;
    if (dist < sp * g_frametime + 0.5f) { EF(s, F_ORG) = p[0]; EF(s, F_ORG + 1) = p[1]; E->wp++; g_done = 1; return; }
    EF(s, F_ORG) += dx / dist * sp * g_frametime; EF(s, F_ORG + 1) += dy / dist * sp * g_frametime;
}
static void b_RotateToNextWP(u32 args)
{
    int s = self_ent(); Ent *E; float *p, want, d, step;
    (void)args;
    g_done = 1;
    if (s < 0) return;
    E = &g_ents[s];
    if (!E->path || E->wp >= E->npath) return;
    p = E->path + 8 * E->wp;
    want = (float)(atan2(p[1] - EF(s, F_ORG + 1), p[0] - EF(s, F_ORG)) * 57.29578) - 90.0f;
    d = angdiff(want - EF(s, F_ANG + 2)); step = (EF(s, F_TURN) > 0 ? EF(s, F_TURN) : 90) * g_frametime;
    if (fabs(d) > step) { EF(s, F_ANG + 2) += d > 0 ? step : -step; g_done = 0; } else EF(s, F_ANG + 2) += d;
}
static void b_GetWaypointDelay(u32 args) { int s = self_ent(); (void)args; ret(s >= 0 && g_ents[s].path && g_ents[s].wp > 0 ? g_ents[s].path[8 * (g_ents[s].wp - 1) + 7] : 0); }
static void b_LockTarget(u32 args) { (void)args; RETBITS = g_player >= 0 ? g_ents[g_player].blk : 0; }
static void b_IsValidTarget(u32 args) { int e = blk2ent(ARGP(0)); ret(e >= 0 && EF(e, F_DEAD) == 0 ? 1.0f : 0.0f); }
static float g_quake;
static void b_CameraQuake(u32 args) { if (ARG(0) > g_quake) g_quake = ARG(0); }
static void b_PushPlayer(u32 args) { if (g_player >= 0) { u32 v = ARGP(0); EF(g_player, F_VEL) += AF(v); EF(g_player, F_VEL + 1) += AF(v + 1); } }
/* inventory: G_* (0x41c810..) */
static float g_upgrade[16], g_missiles, g_missile_type, g_powerup;
static void b_G_GetUpgrade(u32 args) { int i = (int)ARG(0); ret(i >= 0 && i < 16 ? g_upgrade[i] : 0); }
static void b_G_SetUpgrade(u32 args) { int i = (int)ARG(0); if (i >= 0 && i < 16) g_upgrade[i] = ARG(1); }
static void b_G_GetMissiles(u32 args) { (void)args; ret(g_missile_type); }
static void b_G_AddMissiles(u32 args) { g_missile_type = ARG(0); g_missiles += ARG(1); }
static void b_G_UseMissile(u32 args) { (void)args; if (g_missiles > 0) { g_missiles -= 1; ret(1); } else ret(0); }
static void b_G_GetPowerUp(u32 args) { (void)args; ret(g_powerup); }
static void b_G_AddPowerUp(u32 args) { g_powerup = ARG(0); }
static void b_G_UsePowerUp(u32 args) { (void)args; ret(g_powerup); g_powerup = 0; }
char g_hint[128]; float g_hint_time;
static void b_ShowTutorialHint(u32 args) { strncpy(g_hint, vm_str(ARGP(0)), 127); g_hint_time = 4; }
/* pure bit helpers on float values (0x41ca90 / 0x41cad0) */
static void b_SetFlag(u32 args) { ret((float)((int)ARG(0) | (int)ARG(1))); }
static void b_ClearFlag(u32 args) { ret((float)((int)ARG(0) & ~(int)ARG(1))); }
/* FreezeHealth(ent, on): toggles the no-damage flag (0x41ca10) */
static void b_FreezeHealth(u32 args) { int e = blk2ent(ARGP(0)); if (e >= 0) g_ents[e].nodamage = ARG(1) != 0; }
/* PlayerDisableAction(on): keys stop driving p_action, a script (eol.scr: landing) steers instead (0x41ca40) */
int g_player_disabled;
/* PlayerFreezeHealth(on): shield power-up makes the player invulnerable */
static void b_PlayerFreezeHealth(u32 args) { if (g_player >= 0) g_ents[g_player].nodamage = ARG(0) != 0; }
static void b_PlayerDisableAction(u32 args) { g_player_disabled = ARG(0) != 0; if (g_player_disabled) AF(c_action) = 0; }
static void b_SetModel(u32 args) { (void)args; }
static void b_RespawnPlayer(u32 args)
{
    int s = self_ent();
    (void)args;
    if (s < 0) return;
    EF(s, F_DEAD) = 0; EF(s, F_HEALTH) = g_defs[g_ents[s].def].health > 0 ? g_defs[g_ents[s].def].health : 400;
    EF(s, F_ORG) = 640; EF(s, F_ORG + 1) = AF(c_mappos) + 60; EF(s, F_ORG + 2) = 100;
    EF(s, F_VEL) = EF(s, F_VEL + 1) = EF(s, F_VEL + 2) = 0;
    /* the original re-creates the player entity (0x40b160 -> 0x405710): no leftover crash tilt/spin */
    EF(s, F_ANG) = EF(s, F_ANG + 1) = EF(s, F_ANG + 2) = 0;
}
int g_level_end;
static void b_EndLevel(u32 args) { (void)args; g_level_end = 1; }
static void b_nop(u32 args) { (void)args; }

static const Builtin g_builtins[] = {
    { "debug", b_nop }, { "RespawnPlayer", b_RespawnPlayer }, { "EndLevel", b_EndLevel }, { "random", b_random },
    { "crandom", b_crandom }, { "sin", b_sin }, { "cos", b_cos }, { "tan", b_tan }, { "atan", b_atan }, { "abs", b_abs },
    { "min", b_min }, { "max", b_max }, { "lerp", b_lerp }, { "vec_copy", b_vec_copy }, { "vec_add", b_vec_add },
    { "vec_sub", b_vec_sub }, { "vec_ma", b_vec_ma }, { "vec_length", b_vec_length }, { "vec_norm", b_vec_norm },
    { "vec_scale", b_vec_scale }, { "vec_setlen", b_vec_setlen }, { "vec_toyaw", b_vec_toyaw }, { "vec_toangles", b_vec_toangles },
    { "ClearAxis", b_nop }, { "AnglesToAxis", b_nop }, { "create", b_create }, { "remove", b_remove },
    { "activate", b_activate }, { "deactivate", b_deactivate }, { "getentity", b_getentity }, { "setskin", b_nop },
    { "callback", b_callback }, { "AttachEntity", b_AttachEntity }, { "AttachActivate", b_AttachActivate },
    { "AttachDeactivate", b_AttachDeactivate }, { "AttachCallback", b_AttachCallback }, { "ParentCallback", b_ParentCallback },
    { "move", b_move }, { "movex", b_movex }, { "movey", b_movey }, { "movez", b_movez }, { "rotate", b_rotate },
    { "rotatex", b_rotatex }, { "rotatey", b_rotatey }, { "rotatez", b_rotatez }, { "sleep", b_sleep }, { "Shoot", b_Shoot },
    { "Damage", b_Damage }, { "RadialDamage", b_RadialDamage }, { "RotateTo", b_RotateTo }, { "lRotateTo", b_RotateTo },
    { "RotateToClamp", b_RotateToClamp }, { "lRotateToClamp", b_RotateToClamp }, { "MoveToNextWP", b_MoveToNextWP },
    { "lMoveToNextWP", b_MoveToNextWP }, { "RotateToNextWP", b_RotateToNextWP }, { "lRotateToNextWP", b_RotateToNextWP },
    { "GetWaypointDelay", b_GetWaypointDelay }, { "TerrainHeight", b_TerrainHeight }, { "PlaceLight", b_nop },
    { "CameraQuake", b_CameraQuake }, { "LockTarget", b_LockTarget }, { "IsValidTarget", b_IsValidTarget },
    { "StartSound", b_StartSound }, { "StartLoopingSound", b_StartLoopingSound }, { "StopLoopingSound", b_StopLoopingSound }, { "TraceLine", b_nop },
    { "TraceLineDamage", b_nop }, { "Lightning", b_nop }, { "PushPlayer", b_PushPlayer }, { "G_AddPowerUp", b_G_AddPowerUp },
    { "G_UsePowerUp", b_G_UsePowerUp }, { "G_GetPowerUp", b_G_GetPowerUp }, { "G_AddMissiles", b_G_AddMissiles },
    { "G_UseMissile", b_G_UseMissile }, { "G_GetMissiles", b_G_GetMissiles }, { "G_GetUpgrade", b_G_GetUpgrade },
    { "G_SetUpgrade", b_G_SetUpgrade }, { "ShowTutorialHint", b_ShowTutorialHint }, { "PlayerFreezeHealth", b_PlayerFreezeHealth },
    { "PlayerDisableAction", b_PlayerDisableAction }, { "FreezeHealth", b_FreezeHealth }, { "SetFlag", b_SetFlag }, { "ClearFlag", b_ClearFlag },
    { "SetModel", b_SetModel },
};
#define NBUILTINS (int)(sizeof(g_builtins) / sizeof(g_builtins[0]))

int vm_builtin_index(const char *name)
{
    int i;
    for (i = 0; i < NBUILTINS; i++) if (!strcmp(g_builtins[i].name, name)) return i;
    return -1;
}
void vm_call_builtin(int idx, u32 args) { if (idx >= 0 && idx < NBUILTINS) g_builtins[idx].fn(args); }

/* ------------------------------------------------------------------ per-frame update */
float g_scroll = 32;

/* back to the start of the mission (new game from the menu) */
int g_lives100;
void ents_restart(int keep_progress)
{
    int i;
    snd_stop_all();
    float lives = AF(c_lives), score = AF(c_scores), wpn = AF(c_weapon);
    for (i = 0; i < MAX_ENTS; i++) if (g_ents[i].used) { free(g_ents[i].path); g_ents[i].path = 0; g_ents[i].used = 0; }
    g_player = -1;
    for (i = 0; i < g_ninst; i++) g_inst[i].spawned = 0;
    for (i = 0; i < g_ngv; i++) if (g_gv[i].cell != c_camera) AU(g_gv[i].cell) = 0;
    for (i = 0; i < 16; i++) AU(g_camblk + i) = 0;
    AF(g_camblk + 0) = 640; AF(g_camblk + 3) = -45; AF(g_camblk + 7) = 42; AF(g_camblk + 9) = 1;
    AF(c_speedfactor) = 1; AF(c_lives) = 3; AF(c_scores) = 0;
    if (g_lives100) AF(c_lives) = 100;                 /* OPTIONS: 100 LIVES */
    if (keep_progress) { AF(c_lives) = lives; AF(c_scores) = score; AF(c_weapon) = wpn; }
    else { memset(g_upgrade, 0, sizeof(g_upgrade)); g_missiles = g_missile_type = g_powerup = 0; }
    g_quake = 0; g_hint_time = 0; g_hint[0] = 0; g_level_end = 0; g_player_disabled = 0; g_npart = 0;
    g_scroll = 32;
    ents_reset();
}

void ents_reset(void)
{
    int pd = def_find("p_apache");
    float o[3];
    memset(g_ents, 0, sizeof(g_ents));
    if (g_upgrade[0] < 1) g_upgrade[0] = 1;   /* machine gun level 1 (upgrades carry over between missions) */
    if (AF(c_weapon) < 0) AF(c_weapon) = 0; AF(c_mappos) = g_scroll;
    AF(c_waterlevel) = g_world ? g_world->water : -1000;
    o[0] = 640; o[1] = g_scroll - 50; o[2] = 100;
    g_player = ent_spawn(pd, o, 0);
    if (g_player >= 0) {
        if (g_ents[g_player].th.script < 0) vm_thread_init(&g_ents[g_player].th, script_find("player_a.scr"), g_ents[g_player].blk + ENT_CELLS, THREAD_CELLS);
        EF(g_player, F_TYPE) = 1.0f;
        AU(c_player) = g_ents[g_player].blk;
        {
            u32 save = AU(c_self); int i;
            for (i = 0; i < MAX_ENTS; i++)
                if (g_ents[i].used && (i == g_player || g_ents[i].parent == g_player)) { AU(c_self) = g_ents[i].blk; vm_run_event(&g_ents[i].th, 1); }
            AU(c_self) = save;
        }
    }
}

static int is_target(int i)
{
    const ObjDef *o = &g_defs[g_ents[i].def];
    return g_ents[i].used && g_ents[i].active && (o->kind & 1) && EF(i, F_DEAD) == 0 && EF(i, F_HEALTH) > 0;
}
static float ent_radius(int i)
{
    const ObjDef *o = &g_defs[g_ents[i].def];
    return o->model >= 0 ? g_models[o->model].radius * 0.8f : 10.0f;
}


/* ------------------------------------------------------------------ particles */
static float crnd(void) { return (float)(rand() & 0x7fff) / 16383.5f - 1.0f; }
static void ent_world_axes(int i, float m[3][3])
{
    ent_axes(i, m);
    if (g_ents[i].parent >= 0 && !(g_defs[g_ents[i].def].kind & 2)) {
        float pm[3][3], r[3][3]; int a, b, k;
        ent_axes(g_ents[i].parent, pm);
        for (a = 0; a < 3; a++) for (b = 0; b < 3; b++) { r[a][b] = 0; for (k = 0; k < 3; k++) r[a][b] += pm[a][k] * m[k][b]; }
        memcpy(m, r, sizeof(r));
    }
}
static int chain_active(int i)
{
    int n = 0;
    while (i >= 0 && n++ < 8) { if (!g_ents[i].used || !g_ents[i].active) return 0; i = g_ents[i].parent; }
    return 1;
}
static int owner_is_player(int i)
{
    int n = 0;
    while (i >= 0 && n++ < 8) { if (i == g_player || EF(i, F_TYPE) == 4.0f) return 1; i = g_ents[i].parent; }
    return 0;
}
static void ps_emit(int e, const PSDef *q, int psi, float m[3][3])
{
    Particle *pt; float o[3], v[3]; int k;
    if (g_npart >= MAX_PART) return;
    pt = &g_part[g_npart++];
    for (k = 0; k < 3; k++) o[k] = q->off[k] + q->off[3 + k] * crnd();
    if (q->coords == 1) {                          /* cylinder: random horizontal direction, radial speed */
        float a = crnd() * 3.14159f, rr = (float)(rand() & 0x7fff) / 32767.0f;
        v[0] = q->vel[0] + (float)cos(a) * q->vel[3] * rr; v[1] = q->vel[1] + (float)sin(a) * q->vel[4] * rr; v[2] = q->vel[2] + q->vel[5] * crnd();
    } else if (q->coords == 2) {                   /* sphere */
        float a = crnd() * 3.14159f, b = crnd() * 1.5708f, rr = (float)(rand() & 0x7fff) / 32767.0f;
        v[0] = q->vel[0] + (float)(cos(a) * cos(b)) * q->vel[3] * rr; v[1] = q->vel[1] + (float)(sin(a) * cos(b)) * q->vel[4] * rr; v[2] = q->vel[2] + (float)sin(b) * q->vel[5] * rr;
    } else for (k = 0; k < 3; k++) v[k] = q->vel[k] + q->vel[3 + k] * crnd();
    for (k = 0; k < 3; k++) {
        pt->p[k] = EF(e, F_ORG + k) + m[k][0] * o[0] + m[k][1] * o[1] + m[k][2] * o[2];
        pt->v[k] = m[k][0] * v[0] + m[k][1] * v[1] + m[k][2] * v[2];
    }
    pt->age = 0; pt->life = q->life > 0.01f ? q->life : 0.01f;
    pt->size = q->isize[0] + q->isize[1] * (float)(rand() & 0x7fff) / 32767.0f;
    pt->frame = (s16)(q->frame[0] + (q->frame[1] > 0 ? rand() % ((int)q->frame[1] + 1) : 0));
    pt->ps = (s16)psi; pt->from_player = (u8)owner_is_player(e);
}
static float ent_radius(int i);
static int is_target(int i);
static void ps_update(float dt)
{
    int i, j;
    /* emitters */
    for (i = 0; i < MAX_ENTS; i++) {
        const ObjDef *o; const PSDef *q; float m[3][3];
        if (!g_ents[i].used) continue;
        o = &g_defs[g_ents[i].def];
        if (o->ps < 0 || o->ps >= g_nps) continue;
        q = &g_ps[o->ps];
        if (!chain_active(i)) continue;
        ent_world_axes(i, m);
        if (q->once) {
            if (!g_ents[i].ps_done) {
                int n = (int)(q->rate * g_ps_density + 0.5f); if (n < 1) n = 1;
                for (j = 0; j < n; j++) ps_emit(i, q, o->ps, m);
                g_ents[i].ps_done = 1;
            }
        } else {
            g_ents[i].ps_acc += q->rate * g_ps_density * dt;
            if (g_ents[i].ps_acc > 8) g_ents[i].ps_acc = 8;
            while (g_ents[i].ps_acc >= 1) { g_ents[i].ps_acc -= 1; ps_emit(i, q, o->ps, m); }
        }
    }
    /* simulation + touch damage (flamethrowers) */
    for (i = 0; i < g_npart; ) {
        Particle *pt = &g_part[i]; const PSDef *q = &g_ps[pt->ps]; int dead = 0, k;
        for (k = 0; k < 3; k++) { pt->v[k] += q->accel[k] * dt; pt->p[k] += pt->v[k] * dt; }
        pt->age += dt; pt->size += q->dsize * dt;
        if (pt->age >= pt->life || pt->size <= 0) dead = 1;
        if (!dead && q->dmgtype == 2 && pt->from_player) {
            for (j = 0; j < MAX_ENTS; j++) {
                float dx, dy, rr;
                if (!is_target(j) || !in_view(j)) continue;
                dx = EF(j, F_ORG) - pt->p[0]; dy = EF(j, F_ORG + 1) - pt->p[1]; rr = ent_radius(j) + q->dmgr;
                if (dx * dx + dy * dy < rr * rr) { ent_damage(j, q->dmg, 1); dead = 1; break; }
            }
        } else if (!dead && q->dmgtype == 1 && g_player >= 0 && !pt->from_player && EF(g_player, F_DEAD) == 0) {
            float dx = EF(g_player, F_ORG) - pt->p[0], dy = EF(g_player, F_ORG + 1) - pt->p[1], rr = 15 + q->dmgr;
            if (dx * dx + dy * dy < rr * rr) { ent_damage(g_player, q->dmg, 0); dead = 1; }
        }
        if (dead) g_part[i] = g_part[--g_npart]; else i++;
    }
    /* one-shot emitters that were created on their own are done once they fired */
    for (i = 0; i < MAX_ENTS; i++)
        if (g_ents[i].used && g_ents[i].parent < 0 && g_ents[i].ps_done && g_defs[g_ents[i].def].ps >= 0 && g_defs[g_ents[i].def].script < 0) ent_remove(i);
}

void r_draw_particle(const Texture *tex, const float pos[3], float half, int mode, int k, int nodepth, int u0, int v0, int uw, int vh);
static void ps_draw(void)
{
    int i;
    for (i = 0; i < g_npart; i++) {
        const Particle *pt = &g_part[i]; const PSDef *q = &g_ps[pt->ps];
        const Texture *t; float tt = pt->age / pt->life, a; int nf, f, fw, fh, k;
        if (q->tex < 0 || q->tex >= g_notex) continue;
        t = &g_otex[q->tex];
        a = q->fade > 0 ? (tt < q->fade ? 1.0f : 1.0f - (tt - q->fade) / (1.0f - q->fade + 1e-4f)) : 1.0f - tt;
        a *= q->color[3] * (q->color[0] + q->color[1] + q->color[2]) / 3.0f;
        k = (int)(a * 32 + 0.5f); if (k <= 0) continue; if (k > 32) k = 32;
        nf = q->cols * q->rows; f = pt->frame;
        if (q->anim) f += (int)(tt * nf);
        f %= nf; if (f < 0) f = 0;
        fw = t->w / q->cols; fh = t->h / q->rows;
        r_draw_particle(t, pt->p, pt->size * 0.5f, q->blend == 2 ? 1 : q->blend == 3 ? 2 : 0, k, q->nodepth, (f % q->cols) * fw, (f / q->cols) * fh, fw, fh);
    }
}

void ents_update(float dt, int p_action)
{
    int i, j;
    g_frametime = dt;
    AF(c_frametime) = dt;
    if (!g_player_disabled) AF(c_action) = (float)p_action;
    AF(g_camblk + 7) = 42.0f * AF(g_camblk + 9);
    g_scroll += AF(g_camblk + 7) * dt;
    if (g_scroll > (g_world->H - 14) * 40.0f) { g_scroll = (g_world->H - 14) * 40.0f; AF(g_camblk + 7) = 0; }
    AF(c_mappos) = g_scroll;
    if (g_hint_time > 0) g_hint_time -= dt;
    /* map objects with scripts become live when they get near the view */
    for (i = 0; i < g_ninst; i++) {
        Inst *n = &g_inst[i];
        if (!n->spawned && n->y < g_scroll + 1150) {
            float o[3]; int e;
            if (n->y < g_scroll - 100) { n->spawned = 1; continue; }
            o[0] = n->x; o[1] = n->y; o[2] = world_height(g_world, n->x, n->y);
            g_trace.stage = 1; g_trace.ent = -1; g_trace.def = g_defs[n->def].name;
            e = ent_spawn(n->def, o, 0);
            if (e < 0) continue;                     /* no free slot: try again next frame (bosses must not be lost) */
            n->spawned = 1;
            EF(e, F_ANG + 2) = n->ang;
            g_ents[e].item = n->item;
            if (n->npath) { g_ents[e].npath = n->npath; g_ents[e].path = (float *)malloc(n->npath * 32); memcpy(g_ents[e].path, n->path, n->npath * 32); }
            {
                u32 save = AU(c_self); int k;
                for (k = 0; k < MAX_ENTS; k++)
                    if (g_ents[k].used && (k == e || g_ents[k].parent == e)) { AU(c_self) = g_ents[k].blk; vm_run_event(&g_ents[k].th, 1); }
                AU(c_self) = save;
            }
        }
    }
    for (i = 0; i < MAX_ENTS; i++) if (g_ents[i].used) { g_ents[i].prev[0] = EF(i, F_ORG); g_ents[i].prev[1] = EF(i, F_ORG + 1); g_ents[i].prev[2] = EF(i, F_ORG + 2); }
    /* think */
    for (i = 0; i < MAX_ENTS; i++) {
        if (!g_ents[i].used || !g_ents[i].active) continue;
        if (g_ents[i].parent >= 0 && g_ents[i].parent < MAX_ENTS && g_ents[g_ents[i].parent].used) {
            int p = g_ents[i].parent; float o[3];
            tag_world(p, g_ents[i].tag, o);
            EF(i, F_ORG) = o[0]; EF(i, F_ORG + 1) = o[1]; EF(i, F_ORG + 2) = o[2];
        }
        AU(c_self) = g_ents[i].blk;
        g_trace.stage = 2; g_trace.ent = i; g_trace.def = g_defs[g_ents[i].def].name;
        vm_run_event(&g_ents[i].th, 0);
        if (!g_ents[i].used) continue;
        EF(i, F_AGE) += dt;
        if (g_defs[g_ents[i].def].flags & (FL_ONGROUND | FL_ONGROUND_NORMAL) && g_ents[i].parent < 0)
            EF(i, F_ORG + 2) = world_height(g_world, EF(i, F_ORG), EF(i, F_ORG + 1));
    }
    /* touch (event 3) */
    for (i = 0; i < MAX_ENTS; i++) {
        const ObjDef *o;
        if (!g_ents[i].used || !g_ents[i].active) continue;
        o = &g_defs[g_ents[i].def];
        g_trace.stage = 3; g_trace.ent = i; g_trace.def = o->name;
        if (o->touch == 2) {
            for (j = 0; j < MAX_ENTS && g_ents[i].used; j++) {
                float r, ax, ay, bx, by, px, py, sx, sy, t, l2, dx, dy;
                if (j == i || !is_target(j) || !in_view(j)) continue;          /* attached parts with health (boss cannons) are hittable too */
                r = ent_radius(j) + (o->flags & FL_POINT_COLLISION ? 0 : ent_radius(i));
                /* swept circle test along this frame's motion: long frames on the phone must not skip targets */
                ax = g_ents[i].prev[0]; ay = g_ents[i].prev[1]; bx = EF(i, F_ORG); by = EF(i, F_ORG + 1);
                px = EF(j, F_ORG); py = EF(j, F_ORG + 1);
                sx = bx - ax; sy = by - ay; l2 = sx * sx + sy * sy;
                t = l2 > 0 ? ((px - ax) * sx + (py - ay) * sy) / l2 : 1;
                if (t < 0) t = 0; if (t > 1) t = 1;
                dx = px - (ax + sx * t); dy = py - (ay + sy * t);
                if (dx * dx + dy * dy < r * r) {
                    AU(c_self) = g_ents[i].blk; AU(c_other) = g_ents[j].blk;
                    vm_run_event(&g_ents[i].th, 3);
                    break;
                }
            }
        } else if (o->touch == 1 && g_player >= 0 && i != g_player && EF(g_player, F_DEAD) == 0) {
            float dx = EF(g_player, F_ORG) - EF(i, F_ORG), dy = EF(g_player, F_ORG + 1) - EF(i, F_ORG + 1);
            float r = ent_radius(g_player) + ent_radius(i);
            if (dx * dx + dy * dy < r * r) {
                AU(c_self) = g_ents[i].blk; AU(c_other) = g_ents[g_player].blk;
                vm_run_event(&g_ents[i].th, 3);
            }
        }
    }
    g_trace.stage = 8;
    ps_update(dt);
    ents_sound_update();
    g_trace.stage = 4;
    /* cleanup of things that left the playfield */
    for (i = 0; i < MAX_ENTS; i++) {
        float y, x;
        if (!g_ents[i].used || i == g_player || g_ents[i].parent >= 0) continue;
        x = EF(i, F_ORG); y = EF(i, F_ORG + 1);
        if (y < g_scroll - 300 || y > g_scroll + 1600 || x < -400 || x > g_world->W * 40 + 400) ent_remove(i);
        else if (EF(i, F_AGE) > 30 && (g_defs[g_ents[i].def].flags & FL_TEMPORARY) && g_defs[g_ents[i].def].script < 0) ent_remove(i);   /* stray script-less effects only: bosses are FL_TEMPORARY too */
    }
    /* parentless orphans of removed parents */
    for (i = 0; i < MAX_ENTS; i++)
        if (g_ents[i].used && g_ents[i].parent >= 0 && !g_ents[g_ents[i].parent].used) ent_remove(i);
    g_quake *= 0.9f;
}

/* ------------------------------------------------------------------ drawing */
void r_draw_model(const Texture *tex, const MVert *v, int n, const float rot[3][3], const float pos[3], int flags, float scale, float bright);
int r_sphere_visible(const float pos[3], float r, int fog);
int g_cull_models;
void r_draw_sprite(const Texture *tex, const float pos[3], float half, int flags, float bright);
void r_sprite_cell(int cu, int cv, int cw, int ch);
void r_draw_mark(const Texture *tex, const float pos[3], float half, int flags, float bright);

void r_outline_mark(int on);
void r_outline_draw(u16 color);
int g_outline = 1;                      /* red enemy outline (OPTIONS) */
void ents_draw(const World *w)
{
    int i;
    (void)w;
    g_cull_models = 0;
    for (i = 0; i < MAX_ENTS; i++) {
        const ObjDef *o; float m[3][3], p[3];
        int fl;
        if (!g_ents[i].used || !g_ents[i].active) continue;
        o = &g_defs[g_ents[i].def];
        if (o->flags & FL_NODRAW) continue;
        g_trace.stage = 6; g_trace.ent = i; g_trace.def = o->name;
        p[0] = EF(i, F_ORG); p[1] = EF(i, F_ORG + 1); p[2] = EF(i, F_ORG + 2);
        fl = (o->blend == BL_ADD ? 32 : 0) | (o->rflags & 1 ? 16 : 0) | (o->rflags & 2 ? 64 : 0);
        {
            float sc = EF(i, F_32), br = (EF(i, F_28) + EF(i, F_28 + 1) + EF(i, F_28 + 2)) / 3.0f;
            if (sc <= 0) sc = 1;
            if (EF(i, F_28) == 0 && EF(i, F_28 + 1) == 0 && EF(i, F_28 + 2) == 0) br = 1;
        if (o->model >= 0) {
            const Model *md = &g_models[o->model];
            if (!r_sphere_visible(p, md->brad * sc, !(fl & 32))) { g_cull_models++; continue; }   /* off screen or beyond the fog */
            ent_axes(i, m);
            if (g_ents[i].parent >= 0 && !(o->kind & 2)) {
                /* attached parts inherit the parent's orientation, then their own spin */
                float pm[3][3], r[3][3]; int a, b, k;
                ent_axes(g_ents[i].parent, pm);
                for (a = 0; a < 3; a++) for (b = 0; b < 3; b++) { r[a][b] = 0; for (k = 0; k < 3; k++) r[a][b] += pm[a][k] * m[k][b]; }
                memcpy(m, r, sizeof(m));
            }
            {   /* living enemies (and their attached parts) get a thin red outline so they stand out */
                int k = i, n = 0, en = 0;
                if (g_outline && !(fl & 32) && EF(i, F_DEAD) == 0)
                    while (k >= 0 && n++ < 4) { if ((g_defs[g_ents[k].def].kind & 1) && EF(k, F_DEAD) == 0) { en = 1; break; } k = g_ents[k].parent; }
                if (en) r_outline_mark(1);
                r_draw_model(md->tex >= 0 ? &g_otex[md->tex] : 0, md->v, md->nverts, m, p, fl, sc, br);
                if (en) r_outline_mark(0);
            }
        } else if (o->type == 2 && o->sprite >= 0) {
            float gz[3]; gz[0] = p[0]; gz[1] = p[1]; gz[2] = world_height(g_world, p[0], p[1]);
            r_draw_mark(&g_otex[o->sprite], gz, (o->mx[0] > 0 ? o->mx[0] : 20) * sc, o->blend == BL_ADD ? 32 : 128, br);
        } else if (o->type && o->sprite >= 0) {
            float half = (o->mx[0] > 0 ? o->mx[0] : 20) * sc;
            if (o->fcols && o->frows) {          /* one frame of the sheet: entity field 33 (set by the scripts) */
                const Texture *t = &g_otex[o->sprite]; int nf = o->fcols * o->frows, f = (int)EF(i, 33), fw = t->w / o->fcols, fh = t->h / o->frows;
                if (f < 0) f = 0; f %= nf;
                r_sprite_cell((f % o->fcols) * fw, (f / o->fcols) * fh, fw, fh);
#ifndef __SYMBIAN32__
                if (getenv("AS_CELL")) printf("CELL %s f %d -> %d,%d %dx%d of %dx%d\n", o->name, f, (f % o->fcols) * fw, (f / o->fcols) * fh, fw, fh, t->w, t->h);
#endif
            }
            r_draw_sprite(&g_otex[o->sprite], p, half, o->blend == 3 ? 128 : fl, br);
        }
        }
    }
    if (g_outline) r_outline_draw(0xF800);
    ps_draw();
}

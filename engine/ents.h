/* SPDX-License-Identifier: GPL-3.0-or-later
   Air Strike 3D native port for S60v3 FP2 - Copyright (C) 2026 dafidzparkerz
   This program is free software under the GNU GPL v3 or later; see LICENSE. */
#ifndef ENTS_H
#define ENTS_H
#include "vm.h"

/* script-visible entity block (cell offsets, original byte offset = cell*4 from ent+0x7b) */
enum {
    F_REF = 0, F_AGE = 1, F_TYPE = 2, F_BITS = 3, F_DEAD = 4, F_ORG = 5, F_08 = 8, F_START = 11,
    F_ANG = 14, F_VEL = 17, F_20 = 20, F_23 = 23, F_TURN = 24, F_25 = 25, F_28 = 28,
    F_32 = 32, F_33 = 33, F_HEALTH = 34, F_DAMAGE = 35, F_SCORE = 36, F_37 = 37,
    ENT_CELLS = 48, THREAD_CELLS = 96, SLOT_CELLS = ENT_CELLS + THREAD_CELLS
};

typedef struct { float pos[3], dir[3]; char name[32]; } MTag;
typedef struct { int tex, nverts; MVert *v; float radius; int ntags; MTag *tags; float brad; } Model;   /* brad: max vertex distance from the origin (culling) */

typedef struct {
    char name[32];
    s16 model, sprite, script;
    u8 flags, rflags, blend, touch, type, kind;       /* kind: 1 enemy, 2 player */
    u16 nattach;
    float health, score, damage, light, mn[4], mx[4];
    s16 ps;                   /* particle system carried by this (synthetic) def, -1 = none */
    struct { s16 def; u16 fl; char id[32]; char tag[32]; } *attach;
    u8 fcols, frows;          /* sprite sheet ('frames'), 0 = whole texture */
} ObjDef;
#define FL_ONGROUND 1
#define FL_ONGROUND_NORMAL 2
#define FL_TEMPORARY 4
#define FL_NODRAW 8
#define FL_NONTARGET 16
#define FL_POINT_COLLISION 64
#define BL_ALPHA 1
#define BL_ADD 2

typedef struct { char name[32]; s16 missile, flash; float speed; } Weapon;

typedef struct {
    int used, def;
    u32 blk;                  /* arena index of script block */
    Thread th;
    int parent; int tag;      /* attachment */
    int active;
    int nodamage;
    int loopsnd;               /* StartLoopingSound voice handle (original +0x73), -1 none */
    float ps_acc; int ps_done; /* particle emitter state */             /* FreezeHealth (original entity flag 0x10 at +0x1e, checked in 0x405e30) */
    char attach_id[32];
    int item;                 /* object dropped on death */
    int npath, wp; float *path;
    int killed;
    float prev[3];            /* origin at the start of the frame (swept collision) */
} Ent;

#define MAX_ENTS 768
extern Ent g_ents[MAX_ENTS];
extern Model *g_models; extern int g_nmodels;
extern ObjDef *g_defs; extern int g_ndefs;
extern Weapon *g_wpns; extern int g_nwpns;
extern Texture *g_otex; extern int g_notex;
extern int g_player;
extern float g_scroll;

int  objs_load(const char *path, const World *w);
void ents_reset(void);
void ents_restart(int keep_progress);
void objs_free(void);
extern float g_scroll;
int  ent_spawn(int def, const float org[3], int run_init);
void ent_remove(int e);
void ents_update(float dt, int p_action);
void ents_draw(const World *w);
int  def_find(const char *name);
#define EF(e, f) AF(g_ents[e].blk + (f))
void ents_sound_update(void);
void ents_play_sound(const char *name, float x, float y);
extern int g_lives100, g_outline;      /* OPTIONS */
#endif

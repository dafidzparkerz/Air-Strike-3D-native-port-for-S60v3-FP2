/* SPDX-License-Identifier: GPL-3.0-or-later
   Air Strike 3D native port for S60v3 FP2 - Copyright (C) 2026 dafidzparkerz
   This program is free software under the GNU GPL v3 or later; see LICENSE. */
/* RCSL script VM (Air Strike 3D), reimplemented from AirStrike3D.exe 0x41a610.
 * All script-addressable memory lives in one 32-bit cell arena so pointers are 32-bit
 * cell indices on every host (the original stores raw 32-bit pointers in float slots). */
#ifndef VM_H
#define VM_H
#include "aw.h"

#define ARENA_CELLS   (1 << 18)
extern u32 g_arena[ARENA_CELLS];
/* indices are masked so a corrupted pointer can never leave the arena (no access violations on device) */
#define AF(i) (*(float *)&g_arena[(u32)(i) & (ARENA_CELLS - 1)])
#define AU(i) (g_arena[(u32)(i) & (ARENA_CELLS - 1)])

typedef struct {
    char path[64];
    int ndefs, nfuncs, ndata, memsize, strgsize, ncode;
    int entries[5];
    u32 *defcell;          /* arena cell for each DEFS name */
    int *funcidx;          /* builtin index for each FUNC name (-1 = unknown) */
    int (*data)[2];
    char *strg;
    u8 *code;              /* ncode * 14 bytes, little endian */
} Script;

typedef struct {
    int script;            /* index in script table, -1 = none */
    u32 mem;               /* arena index of thread memory */
    int pc;                /* instruction index */
    int sp;
    u32 stack[64];
    float wait;
} Thread;

typedef struct { const char *name; void (*fn)(u32 args); } Builtin;

int  vm_load_script(Script *s, const u8 *data, int size, const char *path);
int  vm_thread_init(Thread *t, int script_index, u32 mem, int memcells);
u32  vm_arena_used(void);
/* event: 0 think, 1 spawn, 2 damage, 3 touch, 4 callback */
void vm_run_event(Thread *t, int event);

/* host interface */
extern Script *g_scripts; extern int g_nscripts;
extern Thread *g_cur;                 /* running thread */
extern float g_retval;                /* original 0x1fb7c0c (bits may hold a pointer) */
#define RETBITS (*(u32 *)&g_retval)
typedef struct { int stage, ent, event, pc; const char *def, *script; } Trace;
extern volatile Trace g_trace;
extern int   g_done;                  /* original 0x1fb7c10 (latent call finished) */
u32  vm_alloc(int cells);
u32  vm_global_cell(const char *name); /* returns cell for a DEFS name */
int  vm_builtin_index(const char *name);
void vm_call_builtin(int idx, u32 args);
const char *vm_str(u32 strg_offset);   /* resolve STRG offset of the running script */
extern float g_frametime;
#endif

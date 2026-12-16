/* SPDX-License-Identifier: GPL-3.0-or-later
   Air Strike 3D native port for S60v3 FP2 - Copyright (C) 2026 dafidzparkerz
   This program is free software under the GNU GPL v3 or later; see LICENSE. */
#include "vm.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>

u32 g_arena[ARENA_CELLS];
static u32 g_arena_top = 256;        /* cells 0..255: "null" guard - scripts that write fields through a null entity (other[34] with other = 0) land here instead of on the globals */
Script *g_scripts; int g_nscripts;
Thread *g_cur;
float g_retval;
volatile Trace g_trace;
int g_vmtrace;
int g_done;

u32 vm_arena_used(void) { return g_arena_top; }

u32 vm_alloc(int cells)
{
    u32 r = g_arena_top;
    if (g_arena_top + cells >= ARENA_CELLS) return 0;
    g_arena_top += cells;
    memset(&g_arena[r], 0, cells * 4);
    return r;
}

static u32 rd32(const u8 *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((u32)p[3] << 24); }

int vm_load_script(Script *s, const u8 *d, int size, const char *path)
{
    const u8 *p = d + 0x38, *end = d + size;
    int i;
    memset(s, 0, sizeof(*s));
    strncpy(s->path, path, 63);
    if (size < 0x38 || memcmp(d, "RCSL", 4)) return -1;
    s->ndefs = rd32(d + 0xc); s->nfuncs = rd32(d + 0x10); s->ndata = rd32(d + 0x14);
    s->memsize = rd32(d + 0x18); s->strgsize = rd32(d + 0x1c); s->ncode = rd32(d + 0x20);
    for (i = 0; i < 5; i++) s->entries[i] = (int)rd32(d + 0x24 + 4 * i);
    s->defcell = (u32 *)calloc(s->ndefs + 1, 4);
    s->funcidx = (int *)calloc(s->nfuncs + 1, sizeof(int));
    s->data = (int (*)[2])calloc(s->ndata + 1, 8);
    while (p + 8 <= end) {
        u32 tag = rd32(p), sz = rd32(p + 4);
        const u8 *q = p + 8;
        if (tag == 0x48534143) {                 /* CASH: precache list, not needed */
            int n = rd32(d + 8);
            for (i = 0; i < n; i++) q += 2 + q[1];
            p = q; continue;
        } else if (tag == 0x53464544 || tag == 0x434e5546) {  /* DEFS / FUNC */
            int n = tag == 0x53464544 ? s->ndefs : s->nfuncs;
            for (i = 0; i < n; i++) {
                char name[256]; int len = q[0];
                memcpy(name, q + 1, len); name[len] = 0;
                if (tag == 0x53464544) s->defcell[i] = vm_global_cell(name);
                else {
                    s->funcidx[i] = vm_builtin_index(name);
                    if (s->funcidx[i] < 0) printf("script %s: unknown builtin %s\n", path, name);
                }
                q += 1 + len;
            }
            p = q; continue;
        } else if (tag == 0x41544144) {          /* DATA */
            for (i = 0; i < s->ndata; i++) { s->data[i][0] = (int)rd32(q + 8 * i); s->data[i][1] = (int)rd32(q + 8 * i + 4); }
        } else if (tag == 0x47525453) {          /* STRG */
            s->strg = (char *)malloc(s->strgsize + 1); memcpy(s->strg, q, s->strgsize); s->strg[s->strgsize] = 0;
        } else if (tag == 0x45444f43) {          /* CODE */
            s->code = (u8 *)malloc(14 * s->ncode + 14); memcpy(s->code, q, 14 * s->ncode);
            sz = 14 * s->ncode;
        }
        p += 8 + sz;
    }
    if (!s->strg) s->strg = (char *)calloc(1, 1);
    return s->code ? 0 : -1;
}

int vm_thread_init(Thread *t, int si, u32 mem, int memcells)
{
    Script *s; int i;
    memset(t, 0, sizeof(*t));
    t->script = si;
    if (si < 0) return 0;
    s = &g_scripts[si];
    if (s->memsize > memcells) { printf("script %s needs %d cells\n", s->path, s->memsize); }
    t->mem = mem;
    memset(&g_arena[mem], 0, memcells * 4);
    for (i = 0; i < s->ndata; i++) {                  /* original 0x41cdcb */
        int kind = s->data[i][0] & 0xffff, idx = (short)(s->data[i][0] >> 16), val = s->data[i][1];
        if (idx < 0 || idx >= memcells) continue;
        if (kind == 2) AU(t->mem + idx) = (u32)val;
        if (kind == 3) AU(t->mem + idx) = t->mem + val;
    }
    t->pc = s->entries[1];
    return 0;
}

const char *vm_str(u32 off)
{
    Script *s = &g_scripts[g_cur->script];
    if (off >= (u32)s->strgsize) return "";
    return s->strg + off;
}

/* operand decoding (0x41a636..0x41a71a): returns an arena cell index */
static u32 g_tmpA, g_tmpB;
static __inline u32 opnd(const Script *s, const Thread *t, int v, int special)
{
    if (v < 0 && !special) return (-v - 1) < s->ndefs ? s->defcell[-v - 1] : ARENA_CELLS - 3;
    return t->mem + v;
}

static int run(Thread *t);

static void call_script(Thread *t, int target, u32 resultcell)
{
    int save = t->pc;
    t->pc = target;
    run(t);
    t->pc = save;
    AU(resultcell) = RETBITS;
}

/* returns 1 after 'ret', 0 after 'end' or a yield (latent call); mirrors 0x41a610 */
static int run(Thread *t)
{
    const Script *s = &g_scripts[t->script];
    int budget = 10000;
    while (budget-- > 0) {
        const u8 *ip;
        int op, mode, a, b, c;
        u32 pa, pb, pc_;
        if (t->pc < 0 || t->pc >= s->ncode) return 0;
        ip = s->code + 14 * t->pc;
        g_trace.pc = t->pc;
        op = ip[0]; mode = ip[1]; a = (int)rd32(ip + 2); b = (int)rd32(ip + 6); c = (int)rd32(ip + 10);
        /* A */
        if (mode & 1) { AU(g_tmpA = ARENA_CELLS - 2) = (u32)a; pa = g_tmpA; }
        else pa = opnd(s, t, a, op == 0x15 || op == 0x1b || op == 0x1c || op == 0x1d);
        if (mode & 2) pa = AU(pa);
        /* B */
        if (mode & 0x10) { AU(g_tmpB = ARENA_CELLS - 1) = (u32)b; pb = g_tmpB; }
        else pb = opnd(s, t, b, op == 0x19 || op == 0x1a);
        if (mode & 0x20) pb = AU(pb);
        /* C */
        pc_ = opnd(s, t, c, 0);
        if (mode & 0x80) pc_ = AU(pc_);
        switch (op) {
        case 0x00: return 0;
        case 0x01: AF(pc_) = AF(pb) * AF(pa); break;
        case 0x02: AF(pc_) = AF(pa) / AF(pb); break;
        case 0x03: AF(pc_) = AF(pb) + AF(pa); break;
        case 0x04: AF(pc_) = AF(pa) - AF(pb); break;
        case 0x05: AF(pc_) = (float)((int)AF(pb) & (int)AF(pa)); break;
        case 0x06: AF(pc_) = (float)((int)AF(pb) | (int)AF(pa)); break;
        case 0x07: AF(pc_) = ((int)AF(pa) || (int)AF(pb)) ? 1.0f : 0.0f; break;
        case 0x08: AF(pc_) = ((int)AF(pa) && (int)AF(pb)) ? 1.0f : 0.0f; break;
        case 0x09: AF(pc_) = ((int)AF(pa) == (int)AF(pb)) ? 1.0f : 0.0f; break;
        case 0x0a: AF(pc_) = ((int)AF(pa) != (int)AF(pb)) ? 1.0f : 0.0f; break;
        case 0x0b: AF(pc_) = AF(pa) > AF(pb) ? 1.0f : 0.0f; break;
        case 0x0c: AF(pc_) = AF(pa) < AF(pb) ? 1.0f : 0.0f; break;
        case 0x0d: AF(pc_) = AF(pa) >= AF(pb) ? 1.0f : 0.0f; break;
        case 0x0e: AF(pc_) = AF(pa) <= AF(pb) ? 1.0f : 0.0f; break;
        case 0x0f: AF(pc_) = (int)AF(pa) == 0 ? 1.0f : 0.0f; break;
        case 0x10: AF(pc_) = -AF(pa); break;
        case 0x11: AU(pa) = AU(pb); break;
        case 0x12: AU(pc_) = AU(pa) + (u32)b; break;                 /* &(*A)[B] */
        case 0x13: if (t->sp < 64) t->stack[t->sp++] = AU(pa); break;
        case 0x14: AU(pb) = t->sp > 0 ? t->stack[--t->sp] : 0; break;
        case 0x15: AU(pc_) = vm_alloc(a / 4 + 1); break;
        case 0x16: case 0x17: break;
        case 0x18: RETBITS = AU(pa); return 1;
        case 0x19: if (AF(pa) != 0.0f) { t->pc += b; continue; } break;   /* jump if != 0 */
        case 0x1a: if (AF(pa) == 0.0f) { t->pc += b; continue; } break;   /* jump if == 0 */
        case 0x1b: t->pc += a; continue;
        case 0x1c:
            if (a < 0) {
                int fi = (-a - 1) < s->nfuncs ? s->funcidx[-a - 1] : -1;
                g_retval = 0;
                if (fi >= 0) vm_call_builtin(fi, t->mem);   /* args always start at m0 (0x1fb7c04 = thread memory); result -> B */
                AU(pb) = RETBITS;
            } else call_script(t, a, pb);
            break;
        case 0x1d: {                                        /* latent call (0x41aa89) */
            g_done = 0;
            if (a < 0) {
                int fi = (-a - 1) < s->nfuncs ? s->funcidx[-a - 1] : -1;
                g_retval = 0;                               /* original clears the done flag first */
                if (fi >= 0) vm_call_builtin(fi, t->mem);   /* args always start at m0 (0x1fb7c04 = thread memory); result -> B */       /* latent builtins set g_done when finished */
            } else {
                int save = t->pc;
                t->pc = a;
                g_done = run(t);
                t->pc = save;
            }
            if (g_done) {
                t->wait = 0; t->pc++; AU(pb) = RETBITS; return 0;
            }
            if (t->wait != 0.0f) {
                t->wait -= g_frametime;
                if (t->wait <= 0) { t->wait = 0; t->pc++; AU(pb) = RETBITS; }
            }
            return 0;
        }
        case 0x1e: t->wait = AF(pa); break;
        default: break;
        }
        t->pc++;
    }
    printf("Script stall detected (%s)\n", s->path);
    return 1;
}

/* 0x41ac00 */
void vm_run_event(Thread *t, int event)
{
    Script *s;
    Thread *save = g_cur;
    if (!t || t->script < 0) return;
    s = &g_scripts[t->script];
    g_cur = t;
    g_trace.event = event; g_trace.script = s->path;
    if (event == 0) {
        if (s->entries[1] >= 0) {
            const u8 *ip;
            run(t);
            ip = s->code + 14 * (t->pc < 0 || t->pc >= s->ncode ? 0 : t->pc);
            if (t->pc < 0 || t->pc >= s->ncode || ip[0] == 0 || ip[0] == 0x18) t->pc = s->entries[1];
        }
    } else {
        static const int map[5] = { 0, 0, 2, 3, 4 };
        int entry = s->entries[map[event]];
        if (entry >= 0) {
            u32 saved[16]; int savepc = t->pc, savesp = t->sp;
            memcpy(saved, &g_arena[t->mem], sizeof(saved));
            t->pc = entry;
            run(t);
            t->pc = savepc; t->sp = savesp;
            memcpy(&g_arena[t->mem], saved, sizeof(saved));
        }
    }
    g_cur = save;
}

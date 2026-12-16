/* SPDX-License-Identifier: GPL-3.0-or-later
   Air Strike 3D native port for S60v3 FP2 - Copyright (C) 2026 dafidzparkerz
   This program is free software under the GNU GPL v3 or later; see LICENSE. */
/* Air Strike 3D E72 port - portable engine core */
#ifndef AW_H
#define AW_H
#include <stddef.h>

#define SCR_W 320
#define SCR_H 240

typedef unsigned short u16;
typedef unsigned char  u8;
typedef unsigned int   u32;
typedef short          s16;

typedef struct { float x, y, z; } vec3;

typedef struct { int w, h, wbits, hbits, has_alpha; u16 *pix; u8 *alpha; } Texture;
typedef struct { float x, y, z, u, v; u16 col; u8 lum, pad; } LVert;
typedef struct { u32 a, b, c; s16 tex; u8 flags, pad; } Tri;
#define TF_ALPHA     1      /* alpha-tested texture */
#define TF_TILE      2      /* decal on terrain */
#define TF_HALF      8      /* 50% translucent (water) */
#define TF_NOCULL   16

typedef struct { u32 first, count; } Band;

typedef struct {
    float x, y, z, nx, ny, nz, u, v;
} MVert;
typedef struct { char name[32]; float pos[3]; } Tag;
typedef struct {
    char name[32]; int tex; int nverts; MVert *v; int ntags; Tag *tags;
} Part;

typedef struct {
    int W, H;
    float fog[5], sun_col[3], sun_dir[3], amb[3], water, hmin, hmax;
    u8 *heights;
    int ntex; Texture *tex;
    int nverts; LVert *v;
    int ntris; Tri *t;
    int nbands; Band *bands;
    int nparts; Part *parts;
} World;

int  world_load(World *w, const char *path);
void world_free(World *w);
float world_height(const World *w, float x, float z);
const Part *world_part(const World *w, const char *name);
void *hb_readfile(const char *path, size_t *size);

typedef struct { float m[3][3]; vec3 pos; float fov_scale, znear, zfar; } Camera;

void r_init(u16 *fb, int pitch_pixels);
void r_clear(u16 color);
void r_set_camera(const Camera *c);
void r_set_fog(float start, float end, u16 color);
void r_draw_world(const World *w, int band0, int band1);
void r_draw_part(const World *w, const Part *p, const float rot[3][3], vec3 pos, float scale);
void camera_lookat(Camera *c, vec3 eye, vec3 target);
void r_text(int x, int y, const char *s, u16 col);
void r_put_pixel(int x, int y, u16 c);
extern int r_stat_tris;

enum { KEY_UP = 1, KEY_DOWN = 2, KEY_LEFT = 4, KEY_RIGHT = 8, KEY_FIRE = 16, KEY_MISSILE = 32, KEY_AUTOFIRE = 64, KEY_BACK = 128 };
extern int g_want_exit;              /* EXIT chosen in the main menu */
extern int g_showfps;                /* OPTIONS: show the fps meter */
void game_pause(void);
void game_start(void);                /* skip the front end (PC test scripts) */
int  game_init(const char *datadir);
void game_tick(int keys);
void game_step(int keys, float dt);    /* one variable-length frame (device) */
void game_render(u16 *fb, int pitch);
void game_debug(char *out);

static __inline vec3 v3(float x, float y, float z) { vec3 r; r.x = x; r.y = y; r.z = z; return r; }
static __inline vec3 vadd(vec3 a, vec3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static __inline vec3 vsub(vec3 a, vec3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static __inline vec3 vmul(vec3 a, float s) { return v3(a.x * s, a.y * s, a.z * s); }
static __inline float vdot(vec3 a, vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static __inline vec3 vcross(vec3 a, vec3 b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
float vlen(vec3 a);
vec3 vnorm(vec3 a);
#endif

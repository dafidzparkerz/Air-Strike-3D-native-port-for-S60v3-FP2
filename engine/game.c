/* SPDX-License-Identifier: GPL-3.0-or-later
   Air Strike 3D native port for S60v3 FP2 - Copyright (C) 2026 dafidzparkerz
   This program is free software under the GNU GPL v3 or later; see LICENSE. */
/* Air Strike 3D demo - Mission 1, driven by the original RCSL scripts */
#include "ents.h"
#include "ui.h"
#include "snd.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>
#include <time.h>
double g_prof[8];
extern int g_cull_models;
static double g_pf_tc, g_pf_world, g_pf_wspan, g_pf_ents, g_pf_espan; static int g_pf_wn, g_pf_wpx, g_pf_wlines, g_pf_en, g_pf_epx;
#ifdef __SYMBIAN32__
double hb_now(void);
static double nowt(void) { return hb_now(); }
#else
static double nowt(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
#endif
#define PROF(k, stmt) { double _t = nowt(); stmt; g_prof[k] += nowt() - _t; }

void r_set_sun(vec3 dir, float amb);
extern char g_hint[128]; extern float g_hint_time; extern int g_level_end;

static World g_w;
float g_camx = 640;                 /* original 0x1ecb9f4 */
static int g_ticks;
int g_autofire = 1;                       /* fire continuously (toggle with KEY_AUTOFIRE) */
static int g_prevkeys;
static float g_menu_scroll = 200;

static char g_datadir[256];
static void scores_load(void);
static void settings_load(void);
static void missions_load(void);
static int load_mission(int n);
int game_init(const char *datadir)
{
    char p[512];
    strncpy(g_datadir, datadir, 255);
    sprintf(p, "%s/ui.dat", datadir);
    ui_load(p);                                   /* optional: without it the menu falls back to text */
    snd_init(datadir);                            /* optional too: silent without sfx.dat */
    settings_load();
    scores_load();
    missions_load();
    return load_mission(1);
}

/* mission names (data/missions.txt, one per line) and unlocked progress */
static char g_mname[24][48]; static int g_nmissions = 1, g_mission = 1, g_unlocked = 1, g_pick = 1;
static float g_intro_time;
static void missions_load(void)
{
    char p[300], line[128]; FILE *f; int n = 0;
    sprintf(p, "%s/missions.txt", g_datadir);
    f = fopen(p, "r");
    if (f) {
        while (n < 24 && fgets(line, sizeof(line), f)) {
            char *e = line + strlen(line); FILE *t;
            while (e > line && (e[-1] == '\n' || e[-1] == '\r')) *--e = 0;
            sprintf(p, "%s/mission%d.awl", g_datadir, n + 1);
            t = fopen(p, "rb"); if (!t) break; fclose(t);     /* only missions that are installed */
            strncpy(g_mname[n], line, 47); n++;
        }
        fclose(f);
    }
    g_nmissions = n > 0 ? n : 1;
    sprintf(p, "%s/progress.dat", g_datadir);
    f = fopen(p, "r");
    if (f) { if (fscanf(f, "%d", &g_unlocked) != 1) g_unlocked = 1; fclose(f); }
    if (g_unlocked < 1) g_unlocked = 1; if (g_unlocked > g_nmissions) g_unlocked = g_nmissions;
    g_pick = g_unlocked;
}
static void progress_save(void)
{
    char p[300]; FILE *f;
    sprintf(p, "%s/progress.dat", g_datadir);
    f = fopen(p, "w"); if (f) { fprintf(f, "%d\n", g_unlocked); fclose(f); }
}

static int g_loaded = 0;
static int load_mission(int n)
{
    char p[512];
    if (g_loaded == n) return 0;
    if (g_loaded) { objs_free(); world_free(&g_w); g_loaded = 0; }
    sprintf(p, "%s/mission%d.awl", g_datadir, n);
    if (world_load(&g_w, p)) return -1;
    sprintf(p, "%s/mission%d.awo", g_datadir, n);
    if (objs_load(p, &g_w)) return -2;
    r_set_sun(vnorm(v3(g_w.sun_dir[0], g_w.sun_dir[1], g_w.sun_dir[2])), (g_w.amb[0] + g_w.amb[1] + g_w.amb[2]) / 3 + 0.25f);
    g_scroll = 32;
    ents_reset();
    g_loaded = n; g_mission = n;
    return 0;
}

void game_step(int keys, float dt);
void game_tick(int keys) { game_step(keys, 0.01f); }

static void play_step(int keys, float dt)
{
    int act = 0;
    if (keys & KEY_UP) act |= 16; if (keys & KEY_DOWN) act |= 32;
    if (keys & KEY_LEFT) act |= 64; if (keys & KEY_RIGHT) act |= 128;
    if ((keys & KEY_AUTOFIRE) && !(g_prevkeys & KEY_AUTOFIRE)) g_autofire = !g_autofire;
    if ((keys & KEY_FIRE) || g_autofire) act |= 1;
    if (keys & KEY_MISSILE) act |= 2;
    g_ticks++;
#ifndef __SYMBIAN32__
    if (getenv("AS_AIM") && g_player >= 0) {          /* test autopilot: line up under the nearest enemy */
        int i, best = -1; float bd = 1e9f;
        for (i = 0; i < MAX_ENTS; i++) {
            float dy;
            if (!g_ents[i].used || !(g_defs[g_ents[i].def].kind & 1) || EF(i, F_DEAD) != 0 || (g_defs[g_ents[i].def].flags & 16)) continue;
            dy = EF(i, F_ORG + 1) - EF(g_player, F_ORG + 1);
            if (dy > 0 && dy < bd) { bd = dy; best = i; }
        }
        act &= ~(64 | 128);
        if (best >= 0) { float dx = EF(best, F_ORG) - EF(g_player, F_ORG); if (dx > 8) act |= 128; if (dx < -8) act |= 64; }
    }
#endif
    if (dt > 0.05f) dt = 0.05f;           /* original runs scripts once per rendered frame with frametime */
    PROF(0, ents_update(dt, act));
#ifndef __SYMBIAN32__
    if (getenv("AS_GOD") && g_player >= 0) g_ents[g_player].nodamage = 1;
#endif
    if (g_player >= 0) {
        float px;
        /* keep the player inside the view: clamp x to the frustum side planes with a 10-unit margin
           (original 0x40bd4d -> 0x41a4d0). Camera has only pitch, so camera-space x = world x - camx. */
        {
            const float s45 = 0.70710678f, halfw = (SCR_W * 0.5f) / ((SCR_H * 0.5f) / 0.57735f);
            float cz = (EF(g_player, F_ORG + 2) - 270.0f) * -s45 + (EF(g_player, F_ORG + 1) - g_scroll) * s45;
            float e = cz * halfw - 28.0f;                 /* original margin is 10; 28 keeps the whole chopper on screen */
            if (e > 0) {
                if (EF(g_player, F_ORG) > g_camx + e) EF(g_player, F_ORG) = g_camx + e;
                if (EF(g_player, F_ORG) < g_camx - e) EF(g_player, F_ORG) = g_camx - e;
            }
        }
        px = EF(g_player, F_ORG);
        /* camera x: dead zone +-48 around player, clamped to [578,702] (0x40bd96..0x40be12) */
        if (px - g_camx > 48) g_camx = px - 48;
        if (px - g_camx < -48) g_camx = px + 48;
        if (g_camx < 578) g_camx = 578; if (g_camx > 702) g_camx = 702;
    }
}

extern int g_player_disabled;
void game_debug(char *out)
{
    int n = 0, i;
    for (i = 0; i < MAX_ENTS; i++) n += g_ents[i].used;
    { extern int g_dbg_shoot, g_dbg_shoot_ok; sprintf(out, "shoot %d/%d pc %d wait %.2f act %.0f ", g_dbg_shoot, g_dbg_shoot_ok, g_player >= 0 ? g_ents[g_player].th.pc : -1, g_player >= 0 ? g_ents[g_player].th.wait : 0, AF(vm_global_cell("p_action"))); out += strlen(out); }
    if (g_player >= 0)
        sprintf(out, "wpn %.0f dead %.0f nd %d dis %d score %.0f arena %u scroll %.0f player %.0f %.0f %.0f vel %.0f %.0f hp %.0f ents %d tris %d", AF(vm_global_cell("p_weapon")), EF(g_player, F_DEAD), g_ents[g_player].nodamage, g_player_disabled, AF(vm_global_cell("p_scores")), vm_arena_used(), g_scroll,
                EF(g_player, F_ORG), EF(g_player, F_ORG + 1), EF(g_player, F_ORG + 2), EF(g_player, F_VEL), EF(g_player, F_VEL + 1),
                EF(g_player, F_HEALTH), n, r_stat_tris);
    else sprintf(out, "scroll %.0f no player ents %d", g_scroll, n);
    out += strlen(out);
    sprintf(out, " | pf world %.1f span %.1f (n %d px %d lines %d) ents %.1f span %.1f (n %d px %d) tc %.2fus cull %d", g_pf_world * 1000, g_pf_wspan * 1000, g_pf_wn, g_pf_wpx, g_pf_wlines,
            g_pf_ents * 1000, g_pf_espan * 1000, g_pf_en, g_pf_epx, g_pf_tc * 1e6, g_cull_models);
#ifndef __SYMBIAN32__
    if (getenv("AS_ENTS")) {
        char *o = out + strlen(out);
        for (i = 0; i < MAX_ENTS && o - out < 20000; i++) if (g_ents[i].used && (getenv("AS_ALL") || g_ents[i].parent < 0) && i != g_player)
            o += sprintf(o, " %s(%.0f,%.0f,%.0f v%.0f,%.0f,%.0f hp%.0f%s%s%s%s)%s", g_defs[g_ents[i].def].name, EF(i, F_ORG), EF(i, F_ORG + 1), EF(i, F_ORG + 2), EF(i, F_VEL), EF(i, F_VEL + 1), EF(i, F_VEL + 2), EF(i, F_HEALTH), EF(i, F_DEAD) != 0 ? ",dead" : "", g_ents[i].nodamage ? ",nd" : "", g_ents[i].active ? "" : ",off", (g_defs[g_ents[i].def].kind & 1) ? ",tgt" : "", g_ents[i].parent >= 0 ? g_defs[g_ents[g_ents[i].parent].def].name : "");
    }
#endif
}

static void play_render(u16 *fb, int pitch, int hud)
{
    Camera c;
    /* original camera (mode "Camera=1", table 0x438ae8): origin (camx, scroll, 270), pitch -45, fov 60 */
    vec3 eye = v3(g_camx, 270.0f, g_scroll);
    vec3 tgt = v3(g_camx, 0.0f, g_scroll + 270.0f);
    if (hud < 0) { eye.z = g_menu_scroll; tgt.z = g_menu_scroll + 270.0f; eye.x = tgt.x = 640; }
    int b0, b1;
    u16 fogc = (u16)((((int)(g_w.fog[0] * 255) >> 3) << 11) | (((int)(g_w.fog[1] * 255) >> 2) << 5) | ((int)(g_w.fog[2] * 255) >> 3));
    char buf[64];
    vm_global_cell("p_scores");
    camera_lookat(&c, eye, tgt);
    c.fov_scale = (SCR_H * 0.5f) / 0.57735f; c.znear = 4; c.zfar = g_w.fog[4] > 0 ? g_w.fog[4] : 2000;
    r_init(fb, pitch);
    r_set_camera(&c);
    r_set_fog(g_w.fog[3], g_w.fog[4], fogc);
    PROF(1, r_clear(fogc));
    b0 = (int)((eye.z - 120) / 320.0f); b1 = (int)((eye.z + 950) / 320.0f) + 1;
    g_trace.stage = 5;
    {   /* every 32nd frame: also time the span loops (timer calls per span, so kept out of the averages) */
        extern int g_rprof, g_rp_n, g_rp_px, g_rp_lines; extern double g_rp_span;
        static int fc; double t0;
        g_rprof = hud >= 0 && (++fc & 31) == 0;
        if (g_rprof) {
            if (g_pf_tc == 0) { int k; t0 = nowt(); for (k = 0; k < 256; k++) nowt(); g_pf_tc = (nowt() - t0) / 257; }
            g_rp_n = g_rp_px = g_rp_lines = 0; g_rp_span = 0;
            t0 = nowt(); r_draw_world(&g_w, b0, b1); g_pf_world = nowt() - t0;
            g_pf_wspan = g_rp_span - g_rp_n * g_pf_tc; g_pf_wn = g_rp_n; g_pf_wpx = g_rp_px; g_pf_wlines = g_rp_lines;
            g_rp_n = g_rp_px = g_rp_lines = 0; g_rp_span = 0;
            t0 = nowt(); ents_draw(&g_w); g_pf_ents = nowt() - t0;
            g_pf_espan = g_rp_span - g_rp_n * g_pf_tc; g_pf_en = g_rp_n; g_pf_epx = g_rp_px;
            g_rprof = 0;
        } else {
            PROF(2, r_draw_world(&g_w, b0, b1));
            if (hud < 0) return;                      /* menu backdrop: terrain only */
            PROF(3, ents_draw(&g_w));
        }
    }
    g_trace.stage = 7;
    if (!hud) return;
    sprintf(buf, "SCORE %d", (int)AF(vm_global_cell("p_scores")));
    r_text(4, 4, buf, 0xffff);
    { int lv = (int)AF(vm_global_cell("p_lives")); sprintf(buf, "LIVES %d", lv < 0 ? 0 : lv); }
    r_text(SCR_W - 60, 4, buf, 0xffe0);
    if (g_hint_time > 0) r_text(8, SCR_H - 14, g_hint, 0xffff);
    if (g_autofire) r_text(4, 14, "AUTO", 0x07ff);
}

/* ------------------------------------------------------------------ front end (splash / menu / pause / end screens) */
enum { ST_SPLASH1, ST_SPLASH2, ST_MENU, ST_SCORES, ST_INFO, ST_LOADING, ST_PLAY, ST_PAUSE, ST_GAMEOVER, ST_COMPLETE, ST_OPTIONS };

/* sound settings (settings.dat: "sfx music") and music per screen (music.txt: menu, mission 1..n) */
static void settings_load(void)
{
    char p[300]; FILE *f; int a = 8, b = 6, l = 0, o = 1, fp = 0;
    sprintf(p, "%s/settings.dat", g_datadir);
    f = fopen(p, "r");
    if (f) { if (fscanf(f, "%d %d %d %d %d", &a, &b, &l, &o, &fp) < 2) { a = 8; b = 6; } fclose(f); }
    g_lives100 = l != 0; g_outline = o != 0; g_showfps = fp != 0;
    if (a < 0 || a > 10) a = 8; if (b < 0 || b > 10) b = 6;
    snd_volume(a, b);
}
static void settings_save(void)
{
    char p[300]; FILE *f;
    sprintf(p, "%s/settings.dat", g_datadir);
    f = fopen(p, "w");
    if (f) { fprintf(f, "%d %d %d %d %d\n", g_snd_sfxvol, g_snd_musvol, g_lives100, g_outline, g_showfps); fclose(f); }
}
static int g_music_cur = -1;
static void music_for(int mission)               /* 0 = menu */
{
    char p[300], line[64]; FILE *f; int n = 0;
    if (mission == g_music_cur) return;
    g_music_cur = mission;
    sprintf(p, "%s/music.txt", g_datadir);
    f = fopen(p, "r");
    if (!f) return;
    while (fgets(line, sizeof(line), f)) {
        char *e = line + strlen(line);
        while (e > line && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ')) *--e = 0;
        if (n++ == mission) { snd_music(line); break; }
    }
    fclose(f);
}
static void ui_sound(int select) { snd_play(snd_find(select ? "sounds/menu2.wav" : "sounds/menu1.wav"), 200, 0, 0); }
static int g_state = ST_SPLASH1, g_sel, g_loading_frames, g_last_rank = -1;
static float g_st;                                 /* time in current state */
int g_want_exit;
int g_showfps;                                  /* OPTIONS: fps meter (drawn by the host) */
static int g_scores[5];

static void scores_load(void)
{
    char p[300]; FILE *f; int i;
    sprintf(p, "%s/scores.dat", g_datadir);
    f = fopen(p, "r");
    for (i = 0; i < 5; i++) g_scores[i] = 0;
    if (!f) return;
    for (i = 0; i < 5; i++) if (fscanf(f, "%d", &g_scores[i]) != 1) break;
    fclose(f);
}
static void scores_add(int s)
{
    char p[300]; FILE *f; int i, r = -1;
    for (i = 0; i < 5; i++) if (s > g_scores[i]) { r = i; break; }
    g_last_rank = r;
    if (r < 0) return;
    for (i = 4; i > r; i--) g_scores[i] = g_scores[i - 1];
    g_scores[r] = s;
    sprintf(p, "%s/scores.dat", g_datadir);
    f = fopen(p, "w");
    if (!f) return;
    for (i = 0; i < 5; i++) fprintf(f, "%d\n", g_scores[i]);
    fclose(f);
}

static void set_state(int s) { g_state = s; g_st = 0; g_sel = 0; }
static const char *menu_main[] = { "start", "scores", "options", "info", "exit" };
static const char *menu_pause[] = { "resume", "quit" };

static int g_keep_progress;
void game_start(void)
{
    const char *e = getenv("AS_MISSION");
    if (e && atoi(e) >= 1) load_mission(g_mission = atoi(e));
    music_for(g_mission);
    ents_restart(0); g_camx = 640; g_intro_time = 3; set_state(ST_PLAY);
}

/* called by the host when the app loses focus (call, menu key...) */
void game_pause(void) { if (g_state == ST_PLAY) { set_state(ST_PAUSE); snd_stop_all(); } }

void game_step(int keys, float dt)
{
    int edge = keys & ~g_prevkeys;
    int ok = edge & KEY_FIRE, back = edge & KEY_BACK;
    g_prevkeys = keys;
    if (dt > 0.05f) dt = 0.05f;
    g_st += dt;
    switch (g_state) {
    case ST_SPLASH1: case ST_SPLASH2:
        music_for(0);
        if (ok || back || g_st > 2.6f) set_state(g_state == ST_SPLASH1 && ui_get("divo") ? ST_SPLASH2 : ST_MENU);
        break;
    case ST_MENU:
        g_menu_scroll += 25 * dt;
        if (g_menu_scroll > (g_w.H - 30) * 40.0f) g_menu_scroll = 200;
        music_for(0);
        if (edge & KEY_UP) { g_sel = (g_sel + 4) % 5; ui_sound(0); }
        if (edge & KEY_DOWN) { g_sel = (g_sel + 1) % 5; ui_sound(0); }
        if (g_sel == 0 && (edge & KEY_LEFT) && g_pick > 1) { g_pick--; ui_sound(0); }
        if (g_sel == 0 && (edge & KEY_RIGHT) && g_pick < g_unlocked) { g_pick++; ui_sound(0); }
        if (ok) {
            ui_sound(1);
            if (g_sel == 0) { g_mission = g_pick; g_keep_progress = 0; set_state(ST_LOADING); g_loading_frames = 0; }
            else if (g_sel == 1) { g_last_rank = -1; set_state(ST_SCORES); }
            else if (g_sel == 2) set_state(ST_OPTIONS);
            else if (g_sel == 3) set_state(ST_INFO);
            else g_want_exit = 1;
        }
        if (back) g_want_exit = 1;
        break;
    case ST_SCORES: case ST_INFO:
        g_menu_scroll += 25 * dt;
        if (ok || back) { ui_sound(1); set_state(ST_MENU); g_sel = 0; }
        break;
    case ST_OPTIONS: {                         /* 0 sfx, 1 music, 2 100 lives, 3 enemy outline, 4 show fps, 5 back */
        int *v = g_sel == 0 ? &g_snd_sfxvol : &g_snd_musvol, old = *v;
        g_menu_scroll += 25 * dt;
        if (edge & (KEY_UP | KEY_DOWN)) { g_sel = (g_sel + ((edge & KEY_UP) ? 5 : 1)) % 6; ui_sound(0); }
        if (g_sel < 2) {
            if ((edge & KEY_LEFT) && *v > 0) (*v)--;
            if ((edge & KEY_RIGHT) && *v < 10) (*v)++;
            if (*v != old) { snd_volume(g_snd_sfxvol, g_snd_musvol); ui_sound(0); }
        } else if (g_sel < 5 && (edge & (KEY_LEFT | KEY_RIGHT) || ok)) {
            int *t = g_sel == 2 ? &g_lives100 : g_sel == 3 ? &g_outline : &g_showfps;
            *t = !*t; ui_sound(1);
        }
        if (back || (ok && g_sel == 5)) { settings_save(); ui_sound(1); set_state(ST_MENU); g_sel = 2; }
        break; }
    case ST_LOADING:
        /* render the loading picture once, then do the (slow) reset on the next step */
        if (++g_loading_frames >= 2) {
            snd_music(0); g_music_cur = -1;
            if (load_mission(g_mission)) { set_state(ST_MENU); break; }
            music_for(g_mission);
            ents_restart(g_keep_progress); g_camx = 640; g_intro_time = 3.5f; set_state(ST_PLAY); g_prevkeys = keys;
        }
        break;
    case ST_PLAY:
        if (back) { set_state(ST_PAUSE); snd_stop_all(); break; }
        play_step(keys, dt);
        if (AF(vm_global_cell("p_lives")) < 0) { scores_add((int)AF(vm_global_cell("p_scores"))); set_state(ST_GAMEOVER); }
        else if (g_level_end) {
            if (g_mission >= g_nmissions) scores_add((int)AF(vm_global_cell("p_scores")));   /* campaign finished */
            if (g_mission < g_nmissions && g_mission + 1 > g_unlocked) { g_unlocked = g_mission + 1; progress_save(); }
            set_state(ST_COMPLETE);
#ifndef __SYMBIAN32__
            printf("LEVEL END mission %d at scroll %.0f score %.0f\n", g_mission, g_scroll, AF(vm_global_cell("p_scores")));
#endif
        }
        if (g_intro_time > 0) g_intro_time -= dt;
        break;
    case ST_PAUSE:
        if (edge & (KEY_UP | KEY_DOWN)) { g_sel ^= 1; ui_sound(0); }
        if (back || (ok && g_sel == 0)) { ui_sound(1); set_state(ST_PLAY); g_prevkeys = keys; }
        else if (ok && g_sel == 1) { ui_sound(1); snd_stop_all(); set_state(ST_MENU); g_sel = 0; }
        break;
    case ST_GAMEOVER: case ST_COMPLETE:
        if (g_state == ST_GAMEOVER) play_step(0, dt);        /* the world keeps burning behind the caption */
        if (g_st > 1.0f && (ok || back || g_st > 6.0f)) {
            if (g_state == ST_COMPLETE && g_mission < g_nmissions) {      /* next mission keeps score, lives, weapons */
                g_mission++; g_pick = g_mission; g_keep_progress = 1; set_state(ST_LOADING); g_loading_frames = 0;
            } else set_state(ST_SCORES);
        }
        break;
    }
}

static void draw_menu(const char **items, int n, int y)
{
    int i;
    for (i = 0; i < n; i++) {
        char nm[16]; const UiImage *m, *h;
        sprintf(nm, "m_%s", items[i]); m = ui_get(nm);
        sprintf(nm, "h_%s", items[i]); h = ui_get(nm);
        if (!m) { r_text(SCR_W / 2 - 30, y + 6, items[i], i == g_sel ? 0xf800 : 0xffff); y += 26; continue; }
        if (i == g_sel) {
            int pulse = 20 + (int)(12 * sinf(g_st * 6.0f));
            ui_blit_center(m, y, UI_ALPHA, 32);
            ui_blit_center(h, y, UI_ADD, pulse);
            ui_blit_center(h, y, UI_ADD, pulse);
        } else ui_blit_center(m, y, UI_ALPHA, 22);
        y += m->h + 8;
    }
}

static int fade_k(float t, float len)
{
    float k = t < 0.5f ? t / 0.5f : t > len - 0.5f ? (len - t) / 0.5f : 1.0f;
    if (k < 0) k = 0;
    return (int)(k * 32);
}

void game_render(u16 *fb, int pitch)
{
    char buf[64]; int i;
    ui_target(fb, pitch);
    switch (g_state) {
    case ST_SPLASH1: case ST_SPLASH2: {
        const UiImage *m = ui_get(g_state == ST_SPLASH1 ? "gh" : "divo");
        r_init(fb, pitch); r_clear(0);
        if (m) ui_blit(m, (SCR_W - m->w) / 2, (SCR_H - m->h) / 2, UI_ALPHA, fade_k(g_st, 2.6f));
        else r_text(100, 116, "AIR STRIKE 3D", 0xffff);
        break; }
    case ST_MENU: case ST_SCORES: case ST_INFO: case ST_OPTIONS:
        play_render(fb, pitch, -1);
        ui_darken(g_state == ST_MENU ? 18 : 10);
        { const UiImage *t = ui_get("title"); if (t) ui_blit_center(t, 8, UI_ADD, 32); else r_text(110, 20, "AIR STRIKE 3D", 0xf800); }
        if (g_state == ST_MENU) {
            draw_menu(menu_main, 5, 58);
            sprintf(buf, "%s MISSION %d %s", g_pick > 1 ? "<" : " ", g_pick, g_pick < g_unlocked ? ">" : " ");
            r_text(SCR_W / 2 - (int)strlen(buf) * 3, 202, buf, g_sel == 0 ? 0xffe0 : 0x8410);
            { char nm[64]; int k; strncpy(nm, g_mname[g_pick - 1], 63); nm[63] = 0; for (k = 0; nm[k]; k++) if (nm[k] >= 'a' && nm[k] <= 'z') nm[k] -= 32;
              r_text(SCR_W / 2 - (int)strlen(nm) * 3, 214, nm, 0xc618); }
        } else if (g_state == ST_OPTIONS) {
            const UiImage *t = ui_get("m_options");
            static const char *lab[6] = { "SOUND EFFECTS", "MUSIC", "100 LIVES", "ENEMY OUTLINE", "SHOW FPS", "BACK" };
            if (t) ui_blit_center(t, 62, UI_ALPHA, 32);
            for (i = 0; i < 6; i++) {
                int y = 92 + i * 19, c = i == g_sel ? 0xffe0 : 0xffff;
                if (i >= 2 && i <= 4) {
                    int on = i == 2 ? g_lives100 : i == 3 ? g_outline : g_showfps;
                    r_text(56, y, lab[i], c);
                    r_text(200, y, on ? "ON" : "OFF", on ? 0x07e0 : 0xf800);
                } else if (i < 2) {
                    int v = i == 0 ? g_snd_sfxvol : g_snd_musvol, k;
                    r_text(56, y, lab[i], c);
                    sprintf(buf, "%s", v > 0 ? "<" : " "); r_text(176, y, buf, c);
                    for (k = 0; k < 10; k++) r_text(186 + k * 7, y, k < v ? "I" : ".", k < v ? c : 0x8410);
                    sprintf(buf, "%s", v < 10 ? ">" : " "); r_text(258, y, buf, c);
                } else r_text(SCR_W / 2 - 12, y + 6, lab[i], c);
            }
            r_text(SCR_W / 2 - 60, SCR_H - 18, "LEFT/RIGHT TO CHANGE", 0x8410);
        } else if (g_state == ST_SCORES) {
            const UiImage *t = ui_get("topscores");
            if (t) ui_blit_center(t, 62, UI_ALPHA, 32);
            for (i = 0; i < 5; i++) {
                sprintf(buf, "%d.   %7d", i + 1, g_scores[i]);
                r_text(SCR_W / 2 - 45, 110 + i * 16, buf, i == g_last_rank ? 0xffe0 : 0xffff);
            }
            r_text(SCR_W / 2 - 54, SCR_H - 18, "PRESS FIRE TO RETURN", 0x8410);
        } else {
            static const char *txt[] = {
                "CONTROLS", "",
                "D-PAD        FLY", "CENTRE KEY   FIRE", "0            MISSILE",
                "1            AUTO FIRE ON/OFF", "RIGHT SOFTKEY  PAUSE", "",
                "DESTROY ENEMIES, PICK UP", "WEAPON UPGRADES AND REACH THE", "END OF THE MISSION.", 0 };
            for (i = 0; txt[i]; i++) r_text(40, 62 + i * 13, txt[i], i == 0 ? 0xffe0 : 0xffff);
            r_text(SCR_W / 2 - 54, SCR_H - 18, "PRESS FIRE TO RETURN", 0x8410);
        }
        break;
    case ST_LOADING: {
        const UiImage *m = ui_get("loading");
        r_init(fb, pitch); r_clear(0);
        if (m) ui_blit(m, (SCR_W - m->w) / 2, (SCR_H - m->h) / 2, UI_ALPHA, 32);
        else r_text(130, 116, "LOADING", 0xffff);
        break; }
    case ST_PLAY:
        play_render(fb, pitch, 1);
        if (g_intro_time > 0 && g_mname[g_mission - 1][0]) {
            char nm[64]; int k; strncpy(nm, g_mname[g_mission - 1], 63); nm[63] = 0;
            for (k = 0; nm[k]; k++) if (nm[k] >= 'a' && nm[k] <= 'z') nm[k] -= 32;
            r_text(SCR_W / 2 - (int)strlen(nm) * 3, 100, nm, 0xffe0);
        }
        break;
    case ST_PAUSE:
        play_render(fb, pitch, 0);
        ui_darken(12);
        draw_menu(menu_pause, 2, 90);
        break;
    case ST_GAMEOVER: case ST_COMPLETE: {
        const UiImage *m = ui_get(g_state == ST_GAMEOVER ? "gameover" : "complete");
        play_render(fb, pitch, 1);
        ui_darken(20);
        if (m) ui_blit_center(m, (SCR_H - m->h) / 2 - 20, UI_ALPHA, fade_k(g_st < 0.5f ? g_st : 1.0f, 10));
        else r_text(120, 100, g_state == ST_GAMEOVER ? "GAME OVER" : "MISSION COMPLETE", 0xffff);
        sprintf(buf, "SCORE %d", (int)AF(vm_global_cell("p_scores")));
        r_text(SCR_W / 2 - 30, SCR_H / 2 + 50, buf, 0xffe0);
        break; }
    }
}

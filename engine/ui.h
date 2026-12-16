/* SPDX-License-Identifier: GPL-3.0-or-later
   Air Strike 3D native port for S60v3 FP2 - Copyright (C) 2026 dafidzparkerz
   This program is free software under the GNU GPL v3 or later; see LICENSE. */
#ifndef UI_H
#define UI_H
#include "aw.h"
typedef struct { char name[16]; int w, h; u16 *pix; u8 *a; } UiImage;
enum { UI_ALPHA = 0, UI_ADD = 1 };
int  ui_load(const char *path);
const UiImage *ui_get(const char *name);
void ui_target(u16 *fb, int pitch);
void ui_blit(const UiImage *m, int x, int y, int mode, int k);
void ui_blit_center(const UiImage *m, int y, int mode, int k);
void ui_darken(int k);
void ui_fill(int x, int y, int w, int h, u16 c);
#endif

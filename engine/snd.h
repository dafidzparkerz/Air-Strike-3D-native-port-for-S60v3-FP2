/* SPDX-License-Identifier: GPL-3.0-or-later
   Air Strike 3D native port for S60v3 FP2 - Copyright (C) 2026 dafidzparkerz
   This program is free software under the GNU GPL v3 or later; see LICENSE. */
/* software sound mixer: sfx voices + one IMA ADPCM music stream, 22050 Hz stereo s16 out */
#ifndef SND_H
#define SND_H
#include "aw.h"

#define SND_RATE 22050

int  snd_init(const char *datadir);          /* loads sfx.dat; 0 = ok */
int  snd_find(const char *name);             /* "sounds\\expl1.wav" -> id, -1 if unknown */
int  snd_play(int id, int vol, int pan, int loop);   /* vol 0..256, pan -256..256; returns handle or -1 */
void snd_set(int h, int vol, int pan);       /* move a (looping) voice */
void snd_stop(int h);
void snd_stop_all(void);
void snd_music(const char *file);            /* file in datadir (trackNN.adp); 0 = stop; same file keeps playing */
void snd_volume(int sfx, int music);         /* 0..10 */
void snd_mix(s16 *out, int frames);          /* host audio callback: interleaved stereo */
extern int g_snd_sfxvol, g_snd_musvol;

#endif

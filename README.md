# Air Strike 3D for Nokia E72 (Symbian S60v3 FP2)

This is a reimplementation of the Air Strike 3D (DivoGames, 2003) engine for the Nokia E72. The E72 has an ARM11 CPU and no GPU.

The repository contains **only the engine and the conversion tools**. It contains no game data. You need your own copy of the PC game to build a playable package.

- `engine/`: portable C engine.
  - Software rasterizer (RGB565, z-buffer, fog, translucency, particles).
  - VM for the game's original RCSL scripts.
  - Entities.
  - Sound mixer.
  - Menus.
- `host/pc_x11.c`: PC test host for X11 and headless scripted runs.
- `symbian/`: S60v3 front end, mmp and pkg files (GnuPoc / GCCE).
- `tools/`: converters from the original game files to the compact E72 formats.
  - `apk.py`: pak extractor.
  - `hmap.py`, `convert.py`: maps and models.
  - `convert_objs.py`: objects, scripts and particles.
  - `convert_sound.py`: sound effects and music.
  - `convert_ui.py`: user interface.
- `TEKNIK_PORTING.md`: explanation of the porting technique (Indonesian).

## Build (outline)
1. Extract your game: `python3 tools/apk.py <game dir> extracted`.
2. Convert the missions, objects, UI and sound into `data/` with the scripts in `tools/`.
3. Build:
   - PC: `gcc -O2 -fno-strict-aliasing -o build/as_pc host/pc_x11.c engine/*.c -lm -ldl`
   - E72: `abld build gcce urel` in `symbian/group`, then `makesis` and `signsis` with your own certificate.

## License
The source code in this repository is free software. You can redistribute and/or modify it under the terms of the **GNU General Public License v3.0 or later** (see `LICENSE`).

The license covers only this port's code and tools. Air Strike 3D, its data, models, textures, scripts, sounds and music belong to their original owners. They are not part of this repository and are not covered by the GPL.

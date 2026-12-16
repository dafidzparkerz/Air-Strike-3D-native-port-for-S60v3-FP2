# Teknik Porting Air Strike 3D ke Nokia E72 (Symbian S60v3)

Tekniknya **reimplementasi engine**: mesin game-nya ditulis ulang, sedangkan data dan skrip aslinya dipakai apa adanya.
Ini bukan emulasi, dan bukan juga menerjemahkan kode `.exe` mentah-mentah ke ARM.

## Kenapa bisa terasa mirip

### 1. Data asli diekstrak dan dikonversi

- File `.apk` game ternyata arsip yang dienkripsi XOR dengan kunci 1024 byte di headernya. Formatnya dipecahkan, lalu semua 1351 file isinya diekstrak (`tools/apk.py`).
- Format-formatnya dibaca lewat reverse engineering, lalu dikonversi ke format ringkas untuk E72:
  - peta ketinggian `.hsc`, yang juga menentukan susunan terrain dan tile jalan (`tools/hmap.py`);
  - model `.mdl`;
  - tekstur `.tga`;
  - definisi objek dan senjata (`tools/convert_objs.py`);
  - sistem partikel `.ps`;
  - suara `.wav` dan musik `.mo3` (`tools/convert_sound.py`).

Jadi peta, posisi musuh, model, dan teksturnya persis milik game aslinya.

### 2. Logika game-nya memang skrip asli

Ini yang paling menentukan.

- Perilaku musuh, pemain, senjata, dan boss di Air Strike 3D ditulis dalam bahasa skrip internal yang dikompilasi jadi bytecode (file `.scr`, disebut RCSL).
- Mesin virtual (VM) skrip itu dibongkar dari `AirStrike3D.exe`: 31 opcode dan 85 fungsi bawaan (builtin) seperti `Shoot`, `RadialDamage`, dan `StartSound`.
- VM-nya ditulis ulang dalam C (`engine/vm.c`, `engine/ents.c`).
- Hasilnya, HP menjalankan **bytecode skrip asli**, bukan tiruan. Pola tembakan, jalur gerak, darah musuh, dan skor semuanya dari skrip itu.

### 3. Angka penting diambil dari `.exe`

Contohnya:

- posisi kamera, sudut −45°, dan FOV 60° dari tabel di 0x438ae8;
- kecepatan scroll;
- batas gerak pemain;
- aturan damage: entitas mati di health ≤ 0;
- entitas yang dinonaktifkan saat jalurnya habis;
- blending tekstur terrain berdasarkan ketinggian.

Setiap ada perbedaan, kode aslinya di `.exe` dicek dengan disassembler.

### 4. Yang benar-benar baru hanya "mesinnya"

Versi PC memakai OpenGL dan kartu grafis, sedangkan E72 tidak punya GPU. Jadi dibuat:

- renderer software sendiri: rasterizer segitiga, z-buffer, kabut, transparansi, partikel (`engine/raster.c`);
- mixer suara sendiri (`engine/snd.c`);
- lapisan Symbian untuk layar, tombol, audio, dan file (`symbian/src/as_s60.cpp`).

## Bagian yang tidak 100% sama

- Resolusi 320×240 dan warna 16-bit. Tekstur model diperkecil jadi 64×64.
- Pencahayaan terrain di-bake ke tekstur, bukan dihitung real-time.
- Musik di-render ulang ke format ADPCM 22 kHz, jadi kualitasnya sedikit turun dari aslinya.
- Beberapa fungsi bawaan masih pendekatan, misalnya `RotateTo` dan `TraceLine`, jadi ada gerakan yang bisa sedikit beda.
- Ada tambahan khusus versi port ini: outline merah pada musuh, opsi 100 LIVES, dan musuh tidak menembak dari dalam kabut.

## Perbandingan

Prinsipnya sama seperti proyek port terkenal seperti OpenMW atau source port Doom: konten dan logikanya tetap milik game asli, hanya mesinnya yang ditulis ulang supaya bisa jalan di perangkat lain.

# Hamsterball Native Port (v0.1)

Port lintas platform berbasis **Pure C++20 + SDL3 + OpenGL ES 3.0** untuk *Hamsterball*, menargetkan **Desktop 64-bit** dan **Android ARM64 (`arm64-v8a`)** tanpa ketergantungan Windows API, DirectX, BASS, maupun *physics engine* pihak ketiga.

> **Bring Your Own Assets (BYOA):** Repositori ini **tidak** menyertakan aset komersial game asli. Anda wajib menyiapkan file aset dari salinan instalasi PC *Hamsterball* milik Anda sendiri.

---

## Status Fitur Saat Ini (`v0.1`)

- **Milestone 1 — Asset Loaders & OpenGL ES 3.0 Renderer**
  - `BinaryReader` little-endian *bounds-checked* yang aman untuk ARM64 (0 *raw struct read*).
  - Parser biner `.MESHWORLD` dan `.MESH` terverifikasi *exact-EOF* beserta CLI inspector (`meshworld_inspect`, `mesh_inspect`) dan ekspor OBJ.
  - Renderer OpenGL ES 3.0 (`#version 300 es`) dengan *case-insensitive texture cache* (`.jpg`, `.png`, `.bmp`), 3-pass rendering (Opaque, Translucent/Glass, Decal), serta mode `FreeCamera` untuk inspeksi.
- **Milestone 2 — Native Ball Physics, Collision, Camera, & Touch Controls**
  - Fisika bola native *fixed-timestep* 100 Hz (`BallPhysics`), kolisi swept-sphere terhadap octree/triangle `.MESHWORLD` (`CollisionWorld`), pantulan dinding, deteksi trigger (`E:NODIZZY`, `E:LIMIT`, `N:GOAL`), serta fall-off & respawn `SAFESPOT`.
  - `FollowCamera` dengan dukungan spline `CameraLocus` + transformasi visual `Sphere.MESH` transparan dan `Hamster-Waiting`/`Trot1..3.MESH`.
  - `InputMapper` terpadu: Keyboard (`WASD`/Panah), Mouse relatif, Gamepad SDL3, serta **Touch Trackpad relatif Android** (geser layar untuk menggulirkan bola, ketuk sudut kiri atas **`RESET`** atau tap dua jari cepat untuk reset bola, ketuk sudut kanan atas **`CAM`** untuk beralih `FollowCamera`/`FreeCamera`).
- **Android ARM64 Wrapper (`android/`)**
  - `SetupActivity` (launcher) dengan tombol **Import Assets (.ZIP)** via Android Storage Access Framework (SAF) yang mengekstrak aset ke penyimpanan internal (`SDL_GetPrefPath`) lalu otomatis membuka `GameActivity` (`SDLActivity`, `sensorLandscape`, fullscreen immersive).

---

## Menyiapkan Paket Aset BYOA (`hamsterball_assets.zip`)

Dari folder instalasi PC *Hamsterball* orisinal Anda, kompress tiga folder utama berikut menjadi satu arsip ZIP bernama `hamsterball_assets.zip`:

```text
hamsterball_assets.zip
├── Levels/      # wajib mencakup LevelCascade.MESHWORLD (dan level .MESHWORLD lainnya)
├── Meshes/      # wajib mencakup Sphere.MESH, Hamster-Waiting.MESH, Hamster-Trot1..3.MESH
└── Textures/    # seluruh tekstur .png, .jpg, .bmp
```

- Importer Android bersifat **case-insensitive dan fleksibel**: struktur ZIP tetap terbaca baik jika `Levels/`, `Meshes/`, dan `Textures/` berada langsung di root ZIP maupun di dalam satu subfolder pembungkus.
- Untuk Desktop, Anda dapat menyalin/menautkan ketiga folder tersebut ke `assets/` di root repo (otomatis terdeteksi) atau mengirim path melalui flag CLI `--level`, `--textures`, dan `--meshes`.

---

## Build Desktop (CMake + Ninja)

### 1. Headless CLI & Unit Tests (CTest — tanpa perlu aset asli)

```bash
cmake -S . -B build/headless -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build/headless
ctest --test-dir build/headless --output-on-failure
```

*(Saat `LevelCascade.MESHWORLD` tidak tersedia di `assets/`, `physics_unit_tests` menjalankan suite simulasi arena sintetis secara penuh dan melewati tes file eksternal dengan status PASS.)*

### 2. Desktop Viewer (SDL3 + OpenGL ES 3.0)

```bash
cmake -S . -B build/desktop -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DHAMSTERBALL_ENABLE_SDL3=ON
cmake --build build/desktop
ctest --test-dir build/desktop --output-on-failure
```

Menjalankan viewer (otomatis mencari `assets/Levels/LevelCascade.MESHWORLD` atau gunakan flag eksplisit):

```bash
./build/desktop/hamsterball_viewer \
  --level assets/Levels/LevelCascade.MESHWORLD \
  --textures assets/Textures \
  --meshes assets/Meshes
```

Kontrol Desktop: `WASD`/Panah (gerak), `R` (reset bola ke titik start), `C` / `F1` (toggle `FollowCamera` ↔ `FreeCamera`), `T` (overlay trigger wireframe), klik kanan + drag (putar `FreeCamera`).

---

## Build Android ARM64 (`arm64-v8a`)

### Opsi A — Unduh APK dari GitHub Actions (Disarankan)

1. Buka tab **[Actions](https://github.com/Sulthon-Fn/hamsterball-port/actions)** pada repositori ini.
2. Pilih run terbaru dari workflow **Build & Test (Desktop + Android ARM64)** yang berstatus hijau.
3. Unduh artifact **`hamsterball-port-arm64-debug`** berisi `app-debug.apk`.
4. Pasang APK pada perangkat Android ARM64 (Android 8.0 / API 26+), buka aplikasi, lalu ketuk **Import Assets (.ZIP)** dan pilih `hamsterball_assets.zip`.

### Opsi B — Build Lokal dengan Gradle & Android NDK

Prasyarat: **JDK 17**, **Android SDK** (`platforms;android-35`, `build-tools;35.0.0`), **CMake 3.22+**, dan **Android NDK** (mis. `27.2.12479018`).

```bash
cd android
./gradlew assembleDebug
```

Gradle akan otomatis menyinkronkan versi SDL3 (`HAMSTERBALL_SDL3_TAG` di `CMakeLists.txt`) untuk sumber Java `org.libsdl.app.*` dan library native `libSDL3.so` + `libmain.so`. Hasil APK berada di:

```text
android/app/build/outputs/apk/debug/app-debug.apk
```

---

## Dokumentasi Teknis

- [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) — Prinsip arsitektur & aturan lintas platform
- [`docs/SPEC_M1.md`](docs/SPEC_M1.md) — Spesifikasi biner `.MESHWORLD`, tekstur, koordinat LH, dan kamera D3D8
- [`docs/SPEC_MESH.md`](docs/SPEC_MESH.md) — Spesifikasi biner `.MESH` dan animasi frame-swap
- [`docs/SPEC_M2.md`](docs/SPEC_M2.md) — Spesifikasi fisika bola, octree collision, `InputMapper`, dan `FollowCamera`

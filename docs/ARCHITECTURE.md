# Hamsterball Native Port — Arsitektur & Aturan Proyek (`ARCHITECTURE.md`)

Dokumen ini menjadi pedoman arsitektur wajib untuk seluruh pengembangan native port Hamsterball di dalam direktori `port/` (branch `port/native-core`) tanpa mengganggu aset dan dokumentasi reverse engineering di root repositori `hamsterball-re`.

---

## 1. Prinsip & Aturan Non-Negotiable

### 1.1 Source of Truth (Dokumentasi RE sebagai Satu-Satunya Acuan)
- Seluruh struktur data biner, offset file, nama/prefix objek, rumus fisika, parameter kamera, dan urutan render pass **wajib** merujuk pada dokumentasi RE, dekompilasi Ghidra (`analysis/ghidra/`), dan source code exporter resmi (`reference/raptisoft-exporter/`) yang ada di repositori ini.
- **Dilarang menebak** format biner atau konstanta mesin asli. Jika terdapat perbedaan antar dokumen RE (misalnya draft awal vs exporter resmi), wajib diverifikasi ulang terhadap file biner asli di `originals/installed/extracted/` dan dekompilasi Ghidra, lalu catat hasilnya di dokumen spesifikasi (`port/docs/SPEC_*.md`).

### 1.2 Pure C++20 + SDL3 + OpenGL ES 3.0 (Cross-Platform & GPU-Agnostic)
- Seluruh kode di `port/src/` wajib menggunakan **C++20 standar** dan **SDL3** (`FetchContent` di CMake).
- **Dilarang keras** menggunakan API spesifik Windows atau pustaka legacy:
  - Tidak boleh ada `#include <windows.h>` atau Win32 API.
  - Tidak boleh ada DirectX (`d3d8.h`, `dinput.h`, `dsound.h`).
  - Tidak boleh ada pustaka `BASS` (`bass.dll`).
- Backend grafis menggunakan **OpenGL ES 3.0 (`#version 300 es`)** (atau SDL3 GPU API) yang bersifat GPU-agnostic sehingga shader dan pipeline rendering berjalan identik pada Desktop 64-bit (Linux/Windows/macOS via EGL/ANGLE/Mesa) maupun Android ARM64 (Adreno, Mali, PowerVR).
- Seluruh akses I/O aset (level, tekstur, model, XML, audio) wajib melalui abstraksi **SDL3 (`SDL_IOFromFile` / `SDL_LoadFile`)** agar kompatibel dengan filesystem Desktop maupun Android APK `AssetManager`.

### 1.3 ARM64-Safe Binary Parsing
- File aset asli (`.MESHWORLD`, `.MESH`, `font.description`, dsb.) diekspor dari arsitektur **x86 32-bit little-endian**, sedangkan target port kita adalah **Desktop 64-bit (x86_64/arm64)** dan **Android ARM64**.
- **Dilarang keras** membaca file biner langsung ke `struct` C++ menggunakan `fread`, `memcpy` mentah ke struct, atau `reinterpret_cast` (rawan *struct padding mismatch*, *strict aliasing UB*, dan *unaligned access* di ARM64).
- Seluruh pembacaan biner wajib melalui kelas **`BinaryReader`** (`port/src/core/BinaryReader.hpp`):
  - Little-endian eksplisit (dirakit byte-per-byte + `std::bit_cast` untuk IEEE-754 `float`/`double`).
  - Tipe lebar tetap eksplisit (`int8_t`, `uint8_t`, `int16_t`, `uint16_t`, `int32_t`, `uint32_t`, `float`).
  - *Overflow-safe bounds-checking* pada setiap operasi `read_*` dan `skip` (`count <= remaining()`).
  - Validasi struktural ketat (batas ukuran array, indeks strip/vertex, kedalaman rekursi octree, dan exact-EOF).

### 1.4 Tanpa Physics Engine Pihak Ketiga
- **Dilarang** memasang Bullet, PhysX, Jolt, Box2D, atau engine fisika pihak ketiga lainnya.
- Fisika bola, deteksi kolisi bola-terhadap-segitiga, *SpatialTree* / octree culling, gesekan/pantulan, zona tar/air, dan event kolisi (`N:`/`E:`) wajib diimplementasikan secara native mengikuti dokumentasi di `docs/physics/` dan dekompilasi `analysis/`.

### 1.5 Strategi Build & Verifikasi
- **Desktop-First**: Setiap fitur wajib sukses dikompilasi (0 error, minim/0 warning dengan `-Wall -Wextra -Wpedantic`), lolos uji otomatis/CLI (termasuk validasi memory-safety ASan/UBSan bila relevan), dan diverifikasi di Desktop (CMake + Ninja) sebelum diuji pada build Android NDK.
- **Pemisahan Target CMake**:
  - `hamsterball_core` (`STATIC`): `BinaryReader`, parser `.MESHWORLD`/`.MESH`, data game, fisika (tanpa ketergantungan windowing).
  - `hamsterball_render` (`STATIC`): math 3D LH→GL-NDC, loader GLES 3.0, texture cache *case-insensitive*, kamera, renderer level & model.
  - Entrypoint platform:
    - Desktop: `add_executable(hamsterball ...)` (mendukung mode CLI test & 3D viewer interaktif).
    - Android NDK (`if(ANDROID)`): `add_library(main SHARED ...)` ditautkan ke `SDL3::SDL3`, `GLESv3`, `EGL`, `android`, `log`.

---

## 2. Struktur Direktori Target (`port/`)

```text
hamsterball-re/                  # Root repositori RE (tidak diubah kecuali .gitignore)
├── docs/                        # Dokumentasi reverse engineering (Source of Truth)
├── analysis/                    # Dekompilasi Ghidra & katalog fungsi/objek
├── reference/raptisoft-exporter/# Source code exporter resmi 3DS Max (MeshWorldExport & MeshExport)
├── originals/                   # Aset game asli untuk referensi & pengujian lokal
└── port/                        # Subfolder Native Port (branch: port/native-core)
    ├── CMakeLists.txt           # Konfigurasi CMake + SDL3 FetchContent (Desktop & Android NDK)
    ├── docs/
    │   ├── ARCHITECTURE.md      # Dokumen ini (aturan & arsitektur proyek)
    │   └── SPEC_M1.md           # Spesifikasi teknis Milestone 1 (.MESHWORLD, tekstur, kamera, D3D8->GLES3)
    ├── src/
    │   ├── core/                # BinaryReader, MeshWorldLoader, MeshLoader, AssetIndex
    │   ├── render/              # Math3D, GlApi (GLES 3.0), TextureCache, Camera, Renderer
    │   ├── physics/             # (M2+) Fisika bola & kolisi native sesuai docs/physics/
    │   ├── game/                # (M2+) State race, objek dinamis, collision event dispatcher
    │   ├── audio/               # (M4)  Audio cross-platform berbasis SDL3 / OGG / tracker
    │   └── main.cpp             # Entrypoint Desktop (CLI + Viewer) & Android SDLActivity
    ├── assets/                  # [GITIGNORED] Aset uji lokal (symlink/copy dari originals/)
    └── build/                   # [GITIGNORED] Output build CMake/Ninja
```

---

## 3. Roadmap Milestone

| Milestone | Ruang Lingkup Utama | Kriteria Selesai |
|---|---|---|
| **M1 — Asset & World Viewer** | `CMakeLists.txt` (SDL3), `BinaryReader`, parser `.MESHWORLD` lengkap + CLI test, renderer statis OpenGL ES 3.0 + texture cache *case-insensitive* + free-camera. | 115/115 `.MESHWORLD` lulus parse exact-EOF (0 OOB), level uji terender benar dengan tekstur, normal, UV, dan culling `GL_CW`. |
| **M2 — Models & Ball Physics** | Parser `.MESH` (bola, hamster, objek), fisika bola native (gravitasi, rolling, kolisi segitiga + octree), kamera follow D3D8. | Bola menggelinding & memantul akurat di `Level1` dan `LevelCascade`. |
| **M3 — Interactive Objects & Rules** | Factory objek (`CreateLevelObjects`), handler event `N:`/`E:` (`N:GOAL`, `E:LIMIT`, `E:NODIZZY`, `N:BUMPER`, `N:TARPIT`, dll.), timer & `RaceData.xml`. | Satu race lengkap dapat dimainkan dari `START1-1` hingga `N:GOAL`. |
| **M4 — Audio, UI, & Android ARM64** | Audio SFX/musik non-BASS, bitmap font & HUD, kontrol sentuh/tilt, integrasi Gradle + Android NDK (`arm64-v8a`). | APK Android ARM64 berjalan lancar dengan parity fitur Desktop. |

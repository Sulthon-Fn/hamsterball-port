# Spesifikasi Teknis Milestone 1 (`port/docs/SPEC_M1.md`)

**Status:** Siap ditinjau sebelum penulisan kode parser C++20 di `port/src/`.
**Sumber Primer Terverifikasi di Repositori Ini:**
- Official Raptisoft 3DS Max Exporters: `reference/raptisoft-exporter/MeshWorldExport/` (`MeshWorldExport.cpp`, `WorldMesh.cpp`, `NodeEnumerator.cpp`, `Mesh.cpp`) dan `reference/raptisoft-exporter/MeshExport/` (`MeshExport.cpp`, `NodeEnumerator.cpp`).
- Dokumentasi RE: `docs/meshworld/`, `docs/rendering/`, `docs/project/`.
- Dekompilasi Ghidra & Function Catalog: `analysis/ghidra/`, `analysis/factory_objects_comprehensive.md`.
- Validasi biner langsung terhadap seluruh aset asli di `originals/installed/extracted/`: **115/115** file `.MESHWORLD`, **33/33** file `.MESH`, dan **245** file tekstur (63 referensi unik di `.MESHWORLD`, 0 hilang).

---

## 1. Struktur Biner Lengkap File Level (`.MESHWORLD`)

### 1.1 Header, Magic Bytes, Versi, & Endianness
- **Endianness:** Little-endian (x86 32-bit).
- **Magic Bytes:** **Tidak ada.**
- **Field Versi:** **Tidak ada.** Byte offset `0x00` langsung berupa `int32_t point_count` (Seksi 1).
- **Validasi Integritas (ARM64-Safe `BinaryReader`):**
  1. Setiap count dan `string_length` harus non-negatif dan berada dalam `reader.remaining()`.
  2. Setiap strip wajib memenuhi `vertex_ref_offset >= 0`, `triangle_count >= 1`, dan `vertex_ref_offset + triangle_count + 2 <= vertex_count`.
  3. Kedalaman rekursi octree dibatasi (mis. maks 64) untuk mencegah *stack overflow* pada input korup.
  4. Setelah Seksi 6 selesai dibaca, kursor wajib berada tepat di **EOF** (`reader.tell() == file_size`). Seluruh **115/115** `.MESHWORLD` asli lolos pengecekan exact-EOF ini.

### 1.2 Primitif Biner Dasar

#### String Length-Prefixed (`MeshWorldExport.cpp:147`)
```text
[int32_t]  length          // Panjang dalam byte TERMASUK NUL terminator (>= 1)
[uint8_t]  chars[length]   // ASCII/Latin-1, diakhiri '\0'
```
- String kosong disimpan sebagai `length = 1` diikuti `0x00`.

#### Material Block (76 byte tetap + opsional string tekstur)
```text
Offset  Ukuran  Tipe       Field
0x00    16      float[4]   ambient  (r, g, b, a)
0x10    16      float[4]   diffuse  (r, g, b, a)
0x20    16      float[4]   specular (r, g, b, a)
0x30    16      float[4]   emissive (r, g, b, a)
0x40    4       float      power (specular shininess exponent)
0x44    4       int32_t    has_reflection (0 atau 1)
0x48    4       int32_t    has_texture    (0 atau 1)
-- Jika has_texture != 0:
0x4C    var     String     texture_filename (bare filename, mis. "OrangeChecker.bmp")
```

---

### 1.3 Layout Sekuensial 6 Seksi / Chunk `.MESHWORLD`

Diverifikasi dari `MeshWorldExport.cpp:304-435` dan `WorldMesh.cpp:259-339`:

```text
================================================================================
SEKSI 1: REF POINTS (Objek Logika, Spawn, Kamera, Factory Triggers)
================================================================================
[int32_t]  point_count
REPEAT point_count times:
  [String]   name                 // mis. "START1-1", "FLAG04", "SAFESPOT", "CAMERALOOKAT"
  [float[3]] position (x, y, z)   // Sudah D3D Y-up (exporter menulis Max x, z, y)
  [float[3]] rotation (rx, ry, rz)// Sudut derajat (exporter menulis Max x, z, y)
  [int32_t]  has_material         // 0 = tidak ada, 1 = ada Material Block
  IF has_material != 0:
    [Material Block]              // 76 byte + opsional texture_filename (mis. bendera)

================================================================================
SEKSI 2: SPLINES (Jalur Kamera & Patroli Musuh)
================================================================================
[int32_t]  spline_count
REPEAT spline_count times:
  [String]   name                 // mis. "CameraLocus", "DAWGPATH1", "BallPath"
  [int32_t]  spline_point_count
  REPEAT spline_point_count times:
    [float[3]] point (x, y, z)    // Sudah D3D Y-up

================================================================================
SEKSI 3: LIGHTS (Sumber Cahaya Directional)
================================================================================
[int32_t]  light_count
REPEAT light_count times:
  [int32_t]  light_type           // 0 = DISTANTLIGHT (satu-satunya tipe yang diekspor)
  IF light_type == 0:
    [float[3]] position (x, y, z) // Sudah D3D Y-up
    [float[3]] lookat   (x, y, z) // Target cahaya (arah ke cahaya = normalize(pos - lookat))
    [float[3]] color    (r, g, b) // RGB [0.0 .. 1.0]

================================================================================
SEKSI 4: BACKGROUND & AMBIENT COLORS (24 byte tetap)
================================================================================
[float[3]] background_color (r, g, b)  // Warna langit / glClearColor
[float[3]] ambient_color    (r, g, b)  // Cahaya ambient global scene

================================================================================
SEKSI 5: GLOBAL VERTEX BUFFER
================================================================================
[int32_t]  vertex_count
REPEAT vertex_count times:        // 32 byte per vertex (8 float IEEE-754)
  [float] x, y, z                 // Posisi (D3D Left-Handed Y-up)
  [float] nx, ny, nz              // Normal permukaan (outward, normalized)
  [float] u, v                    // TexCoord UV (D3D top-left: v = 1.0 - max_v)

================================================================================
SEKSI 6: OCTREE MESH DUMP (Rekursif — Pengganti Index Buffer Mentah)
================================================================================
FUNC ReadOctreeNode():
  [float[3]] bounds_min (x, y, z) // Cube::mCorner1 (12 byte)
  [float[3]] bounds_max (x, y, z) // Cube::mCorner2 (12 byte)
  [int32_t]  submesh_count
  IF submesh_count > 0:
    // Internal node (cabang octree)
    REPEAT submesh_count times:
      ReadOctreeNode()
  ELSE:
    // Leaf node (submesh_count == 0) — langsung geom_count (TIDAK ada field has_data!)
    [int32_t] geom_count
    REPEAT geom_count times:
      [String]         geom_name
      [Material Block] material   // 76 byte + opsional texture_filename
      [int32_t]        strip_count
      REPEAT strip_count times:
        [int32_t] triangle_count     // Jumlah segitiga di strip (>= 1; asli bisa 75+)
        [int32_t] vertex_ref_offset  // Offset indeks awal di Global Vertex Buffer (Seksi 5)
```

### 1.4 Vertex Buffer & Konversi Triangle Strip → Index Buffer
- `.MESHWORLD` tidak menyimpan raw index buffer; seluruh leaf node merujuk ke **satu Global Vertex Buffer** (Seksi 5) hasil penggabungan `WorldMesh::WorldOptimize()` (`WorldMesh.cpp:184-238`).
- Setiap strip adalah **`D3DPT_TRIANGLESTRIP`** sepanjang `triangle_count + 2` vertex berurutan mulai dari `base = vertex_ref_offset` (`Mesh.cpp:129-146`).
- Untuk merender via `GL_TRIANGLES` (gunakan indeks **`uint32_t`** agar bebas batas 65.534 vertex `D3DFMT_INDEX16` mesin asli):
  - Segitiga genap (`t % 2 == 0`): `(base + t, base + t + 1, base + t + 2)`
  - Segitiga ganjil (`t % 2 == 1`): `(base + t, base + t + 2, base + t + 1)`

### 1.5 Klasifikasi Objek, Prefix Geom, & Function Catalog
Engine asli menentukan *render pass* dan perilaku kolisi **dari prefix/tag pada `geom_name`** (case-insensitive, diverifikasi dari binary loader `~0x461680` & `Level_LoadCollision` `0x465260`):

| Prefix / Tag | Flag Engine | Offset | Render Pass (`Scene_RenderAllObjects` `0x45E0E0`) | Kolisi | Contoh |
|---|---|---|---|---|---|
| *(kosong / biasa)* | default | — | Opaque (Z-test ON, Z-write ON, Blend OFF) | Solid | `""`, `Flooring`, `Slide Rims` |
| `S:` | standar | — | Opaque | Solid | `S:WALLS(NOSHADOW)` |
| `N:` | `interactive` | `+0x85D` | Opaque (kecuali `N:GLASS`) | Solid + Trigger Event | `N:GOAL`, `N:BUMPER1`, `N:TARPIT`, `N:SINKPLATFORM` |
| `N:GLASS` | `is_alpha_test` | `+0x860` | Translucent / Alpha-test | Solid + Event | `N:GLASS` |
| `O:` | `is_translucent` | `+0x862` | Translucent (AlphaBlend ON, Z-write OFF) | Solid (pipa/tabung bening) | `O:TOOB`, `O:EXITTOOB` |
| `T:` | `is_decal` | `+0x85F` | Decal (Stencil / depth bias `glPolygonOffset`) | Non-solid bila `(NOCOLLIDE)` | `T:StartSpot(NOCOLLIDE)`, `T:ArrowCurveRight(NOCOLLIDE)` |
| `E:` | `no_render` | `+0x863` | **Tidak dirender (skip)** | Event-only (bola tembus) | `E:LIMIT`, `E:NODIZZY<TIME>200</TIME>`, `E:DROPIN` |
| `(NOSHADOW)` | `no_shadow` | `+0x85E` | Kecualikan dari shadow pass | Mengikuti prefix | `S:WALLS(NOSHADOW)` |
| `(NOCOLLIDE)` | — | — | Dirender normal | Non-solid | Catatan: di `Level1` ada typo asli `T:WarningDecalNOCOLLIDE)` tanpa `(` |
| `(WANTZ)` | `depth_bias_z` | `+0x861` | Pakai Z-buffer saat decal pass | Mengikuti prefix | `T:BULLSEYE(NOCOLLIDE)(WANTZ)` |

**Ringkasan Function Catalog Terkait (dari `analysis/ghidra/` & `analysis/factory_objects_comprehensive.md`):**
- `LoadMeshWorld` (`0x0045DE30`) / `Level::BinaryLoader` (`0x004629E0`): pemuat biner `.MESHWORLD`.
- `Scene_SpawnBallsAndObjects` (`0x0041C5B0`): membaca Ref Points `START1-1`, `START2-1/2`, `SAFESPOT`, `FLAG*`, `BADBALL <CHASE>..<HOME>..`, `MOUSETRAP`, `SECRET`.
- `CreateLevelObjects` (`0x004121D0`), `CreateExpertLevelObjects` (`0x0040E250`), `CreateUpLevelObjects` (`0x004117B0`), `CreateMechanicalObjects` (`0x00417FE0`): factory objek dinamis berbasis prefix Ref Point (`BRIDGE`, `TIPPER`, `BONK`, `POPCYLINDER`, `BLOCKDAWG1/2`, `CATAPULT`, `GLUEBIE`, `FAN`, `SAWBLADE`, `LIFTER`, `GEAR`, `ROTATOR`, `PENDULUM`).
- `DispatchCollisionEvents` (`0x0040C5D0`): handler global 18 event kolisi `N:`/`E:`.
- `App_ResourceLoader` (`0x004298C0`, sebelumnya keliru diberi nama `TimerDisplay`): preloader master 195 aset game.

### 1.6 Peringatan Diskrepansi Antar Dokumen RE
Saat merujuk dokumen RE lama di repo ini, perhatikan 4 temuan koreksi yang sudah diverifikasi terhadap file biner asli:
1. `docs/MESHWORLD_TECHNICAL_SPEC.md` mencantumkan field ekstra `has_data = 1` di leaf node Seksi 6 dan menyebut `triangle_count = 1` selalu. **Tidak benar untuk file asli** (`WorldMesh.cpp:280-281` tidak menulis `has_data`, dan file asli memakai strip hingga 75+ segitiga).
2. `docs/meshworld/BINARY_MESHWORLD_FORMAT.md` adalah draft awal yang keliru menamai Seksi 1–4; acuan final adalah `docs/meshworld/MESHWORLD_BINARY_FORMAT_OFFICIAL.md` dan `reference/raptisoft-exporter/MeshWorldExport/`.
3. `docs/meshworld/MESHWORLD_PARSE_DECOMP.md` (`0x00470930`) adalah parser teks `.ASE` lama, bukan parser biner `.MESHWORLD`.
4. `docs/meshworld/MESH_BINARY_FORMAT.md` keliru menduga offset `0` file `.MESH` adalah nomor versi `1..5` (lihat §2.2 di bawah untuk format `.MESH` terverifikasi).

---

## 2. Format Aset Tekstur & Model Pendukung Level

### 2.1 Aset Tekstur (`Textures/`)
Hasil verifikasi terhadap `originals/installed/extracted/Textures/` (**245 file**):
- **Format:** 210 `.png` (termasuk **54 mipmap manual** seperti `Arrow2-Mip1.png`..`Mip4.png`, `8Ball-Mip1.png`), 27 `.jpg`, dan 8 `.bmp` (ubin checker utama seperti `PinkChecker.bmp`, `OrangeChecker.bmp`, `BlueChecker.bmp`).
- **Cara Referensi di `.MESHWORLD`:** `NodeEnumerator.cpp:220,442` memakai `_splitpath()` sehingga hanya menyimpan **bare filename** tanpa path direktori (di Seksi 1 Ref Point material & Seksi 6 Geom material). Dari 115 `.MESHWORLD`, ditemukan **63 tekstur unik** dan **0 hilang**.
- **Resolusi Path & Case-Insensitivity (Wajib di Linux/Android):**
  - Engine asli (`Graphics_FindOrCreateTexture` `0x00455C50` & `Texture_LoadWithMips` `0x00476770`) memakai prefix `textures\` dengan pencocokan `__stricmp` (*case-insensitive*) dan mencari mipmap `%s%s-mip%d.%s`.
  - **Mismatch aktual pada aset asli:** `.MESHWORLD` mereferensikan `saw.png` sementara nama file di disk adalah `Saw.png`; file mipmap di disk memakai `-Mip1` sedangkan format kode asli `-mip1`; serta ada typo resmi `YelllowChecker.png` (3 huruf `l`).
  - Port wajib membangun indeks *case-insensitive* (`lowercase_filename -> canonical_path`) pada `TextureCache` di `port/assets/Textures/`.
- **Orientasi UV & Sampling OpenGL ES 3.0:**
  - Exporter menulis `v = 1.0 - max_v` (asal `(0,0)` di **kiri-atas**, standar D3D8).
  - Saat decode dengan `stb_image`, biarkan **`stbi_set_flip_vertically_on_load(0)` (false)** agar baris pixel 0 (atas gambar) langsung cocok dengan `v = 0.0` OpenGL ES 3.0 tanpa perlu flip UV maupun gambar.
  - Sampling: `GL_REPEAT` pada S/T, `GL_LINEAR_MIPMAP_LINEAR` (min), `GL_LINEAR` (mag), `glGenerateMipmap`.

### 2.2 Model 3D Pendukung (`.MESH` di `Meshes/`)
> Spesifikasi lengkap, audit winding, animasi frame-swap, dan inventaris seluruh 33 file `.MESH` tersedia di [`SPEC_MESH.md`](./SPEC_MESH.md).

Dipakai untuk bola pemain (`Sphere.MESH`, `SphereBreak1/2.MESH`, `Sphere+Tar.MESH`), hamster (`Hamster-Waiting.MESH`, `Hamster-Trot1..3.MESH`), musuh/rintangan (`8Ball.MESH`, `Sawblade.MESH`, `Bell.MESH`, `Fanblades.MESH`, `Chomper.MESH`, `HammyJudge.MESH`, dll.).

Diverifikasi langsung dari exporter resmi `reference/raptisoft-exporter/MeshExport/` (`MeshExport.cpp:231-263`, `NodeEnumerator.cpp:233-380`) dan lolos **33/33 file `.MESH` asli hingga exact-EOF (0 gagal)**:
```text
[int32_t]  object_count              // Jumlah sub-objek renderable (BUKAN versi!)
REPEAT object_count times:
  [String]   name                    // Length-prefixed + NUL (mis. "Sphere01", "Hamster")
  [float[3]] pivot (x, y, z)         // Pivot dari 3DS Max (ditulis x, y, z)
  [Material] material                // 76 byte + opsional texture_filename (identik .MESHWORLD)
  [int32_t]  strip_count
  REPEAT strip_count times:
    [int32_t] triangle_count
    [Vertex * (triangle_count + 2)]  // INLINE 32-byte vertices (x,y,z, nx,ny,nz, u,v; sudah Y-up!)
[float[6]] bounding_box              // Trailer Cube 24 byte di akhir file (min_x,y,z, max_x,y,z)
```
- **Perbedaan utama dengan `.MESHWORLD`:** `.MESH` tidak memakai Octree maupun Global Vertex Buffer — vertex disimpan *inline* di dalam setiap strip, dan bounding box berada di 24 byte terakhir (EOF).
- File `*.cached` di folder `Levels/` dan `Meshes/` adalah cache kolisi/runtime milik engine asli yang tidak diperlukan saat parsing dari sumber `.MESHWORLD`/`.MESH`.

### 2.3 Aset Pendukung Lainnya
- **Sub-level Prefab (`.MESHWORLD`):** Objek dinamis seperti `Level3-Tipper.MESHWORLD`, `Level4-Catapult.MESHWORLD`, `Level4-Drawbridge.MESHWORLD`, `MouseTrap.MESHWORLD`, `Arena-SpawnPlatform.MESHWORLD`, `Arena-Stands.MESHWORLD` memakai format biner `.MESHWORLD` yang persis sama.
- **Konfigurasi XML:** `RaceData.xml` (time pool, par, batas medali Weasel/Gold/Silver/Bronze, serta parameter `<CAM>` per race) dan `Jukebox.xml` (pemetaan track musik).

---

## 3. Sistem Koordinat, Winding Order Triangle, & Setup Kamera D3D8

### 3.1 Sistem Koordinat
Diverifikasi dari `Matrix_BuildLookAt` (`0x0045B345`), `Matrix_BuildPerspectiveFOV` (`0x0045B48D`), dan `NodeEnumerator.cpp:545-558`:
- **Left-Handed (LH), Y-up** (konvensi Direct3D 8): `+X` = Kanan, `+Y` = Atas, `+Z` = Maju (ke dalam layar).
- **Tanpa Swap Sumbu saat Load:** Exporter 3DS Max sudah melakukan konversi Max Z-up → D3D Y-up saat menulis file. Data posisi, normal, ref points, splines, dan lights di dalam `.MESHWORLD` dibaca langsung sebagai `(x, y, z)`.
- **Skala Unit:** *Game units* (radius bola pemain = `26.0`, diameter = `52.0`, tile standar = `50 × 50`, tebal platform min = `20.0`).

### 3.2 Urutan Winding Triangle & Pemetaan ke OpenGL ES 3.0
Diverifikasi secara geometris terhadap seluruh segitiga `Level1.MESHWORLD` (`even +892/-2, odd +0/-750`) dan `LevelCascade.MESHWORLD` (`even +2307/-1, odd +1/-865`):
- Dalam ruang layar **Left-Handed D3D8**, segitiga front-facing menghadap keluar memiliki winding **Clockwise (CW)** untuk segitiga strip genap `(v0, v1, v2)` dan berbalik untuk ganjil `(v0, v2, v1)`.
- D3D8 memakai default `D3DRS_CULLMODE = D3DCULL_CCW` (membuang sisi belakang CCW, merender CW).

**Strategi Pemetaan ke OpenGL ES 3.0 (1:1 dengan koordinat fisika LH):**
Pertahankan seluruh world/view/physics dalam **Left-Handed Y-up**, lalu gunakan matriks proyeksi **LH→OpenGL-NDC** (`z_ndc ∈ [-1, 1]`, `w_clip = +z_view`):

$$
P_{\text{LH}\to\text{GL}} =
\begin{bmatrix}
\frac{\cot(\text{fovY}/2)}{\text{aspect}} & 0 & 0 & 0 \\
0 & \cot(\text{fovY}/2) & 0 & 0 \\
0 & 0 & \frac{z_f + z_n}{z_f - z_n} & -\frac{2 z_f z_n}{z_f - z_n} \\
0 & 0 & +1 & 0
\end{bmatrix}
$$

- **Culling Normal:** `glEnable(GL_CULL_FACE); glFrontFace(GL_CW); glCullFace(GL_BACK);`
- **Mirror Mode (`App+0x7D2 != 0`):** `Gfx_SetViewMatrix` (`0x00454A30`) menegasikan kolom 0 matriks view (refleksi X), sehingga di GLES 3.0 cukup ganti ke `glFrontFace(GL_CCW)`.
- **Lighting D3D8 Fixed-Function:** Clamp jumlah `emissive + ambient * scene_ambient + diffuse * light_color * max(dot(N, L), 0)` ke **`[0.0, 1.0]` sebelum dikalikan `texColor.rgb`** (`D3DTOP_MODULATE`), dengan `D3DRS_SPECULARENABLE = FALSE` default pada terrain agar ubin tidak *over-exposed*.

### 3.3 Parameter Kamera & Render Pipeline Direct3D 8
Diverifikasi dari `Graphics_Initialize` (`0x00455380`), `Graphics_SetProjection` (`0x00454AB0`), `Graphics_SetViewport` (`0x00454F10`), `Scene_SetCamera` (`0x00419FA0`), dan `CameraLookAt` (`0x00413280`):

| Parameter | Nilai Asli D3D8 | Sumber / Offset |
|---|---|---|
| **Vertical FOV (`fovY`)** | `0.7853982f` rad ($\pi / 4 = 45^\circ$) | `Graphics_SetProjection` (`0x00454AB0`) |
| **Aspect Ratio** | `viewport_w / viewport_h` (4:3 default `800/600`; split-screen dibagi 2) | `Graphics+0x7A0 / Graphics+0x7A4` |
| **Near / Far Clip** | `near = 10.0f` (`20.0f` di `Level_InitScene`), `far = 5000.0f` (dinamis per level) | `Graphics+0x790`, `Graphics+0x794` |
| **View Matrix** | `LookAtLH(eye, target, up = (0, 1, 0))` | `Matrix_BuildLookAt` (`0x0045B345`) |
| **5 Mode Kamera** | Default follow (`cam_target + offset`), Path rail (`CameraLocus`, max offset `700.0f`), Shake (`±50`), Snap countdown, Orbital (`dir = (cos(a), 0.9f, sin(a))`, distance `Scene+0x29C0`; Arena: `angle=45.0f, dist=800.0f`, target `CAMERALOOKAT`) | `Scene_SetCamera` (`0x00419FA0`), `CameraLookAt` (`0x00413280`) |
| **3-Pass Render Pipeline** | (1) Opaque → (2) Translucent/Alpha (`Z-write OFF`, `SRC_ALPHA / ONE_MINUS_SRC_ALPHA`) → (3) Decal (`T:`, depth bias / stencil) | `Scene_RenderAllObjects` (`0x0045E0E0`) |

---

## 4. Sampel Uji Asli Ground-Truth (`originals/installed/extracted/Levels/`)

> **Catatan Penamaan Level:** Di `RaceData.xml`, `<BEGINNERRACE>` adalah **Warm-up Race** (`Level1.MESHWORLD`), sedangkan **Beginner Race** adalah `<CASCADERACE>` (`LevelCascade.MESHWORLD`).

| Prioritas | File Level | Nama Level | Ukuran | Ref Pts | Splines | Lights | Vertices | Octree (Leaves) | Geoms | Strips | Triangles | Tekstur Unik |
|---|---|---|---|---:|---:|---:|---:|---|---:|---:|---:|---:|
| **1 (Smoke)** | `Arena-SpawnPlatform.MESHWORLD` | Spawn Platform | 1.476 B | 0 | 0 | 0 | 34 | 1 (1) | 2 | 11 | 12 | 1 (`PinkChecker.bmp`) |
| **2 (Level 1)** | `Level1.MESHWORLD` | **Warm-up Race** | 87.757 B | 23 | 0 | 1 | 2.539 | 11 (10) | 10 | 447 | 1.645 | 7 |
| **3 (Beginner)** | `LevelCascade.MESHWORLD` | **Beginner Race** | 238.816 B | 63 | 1 (`CameraLocus`) | 1 | 6.473 | 50 (41) | 138 | 1.649 | 3.175 | 10 |
| **4 (Stress)** | `Level2.MESHWORLD` | **Intermediate Race** | 788.217 B | 68 | 1 (`CameraLocus`) | 1 | 22.770 | 51 (42) | 139 | 5.028 | 12.714 | 11 |
| **Full Suite** | **Seluruh 115 `.MESHWORLD`** | Semua Race/Arena/Prefab | — | — | — | — | 448.557 | — | 5.217 | — | 234.956 | 63 (0 hilang) |

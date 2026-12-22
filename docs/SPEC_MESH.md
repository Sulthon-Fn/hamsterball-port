# Spesifikasi Teknis Format Model 3D `.MESH` (`port/docs/SPEC_MESH.md`)

**Status:** Terverifikasi terhadap source code exporter resmi Raptisoft dan seluruh **33/33** file `.MESH` asli di `originals/installed/extracted/Meshes/`.
**Sumber Primer:**
- Official Raptisoft 3DS Max Exporter: `reference/raptisoft-exporter/MeshExport/` (`MeshExport.cpp`, `NodeEnumerator.cpp`, `MeshStripper.cpp`)
- Asset Manifest & Ghidra Analysis: `docs/project/ASSET_MANIFEST.md`, `docs/gameplay/MAGNIFIER_HEAT_SYSTEM.md`, `docs/REF_LOADING_SYSTEM.md`
- Audit biner langsung pada seluruh **33** file `.MESH` di `originals/installed/extracted/Meshes/` (33/33 lolos **exact-EOF**).

---

## 1. Perbandingan `.MESH` vs `.MESHWORLD`

| Aspek | `.MESHWORLD` (Level & Prefab) | `.MESH` (Model 3D Dinamis/Karakter) |
|---|---|---|
| **Exporter Resmi** | `MeshWorldExport` | `MeshExport` |
| **Header Magic / Versi** | Tidak ada (offset 0 = `point_count`) | Tidak ada (offset 0 = `object_count`) |
| **Ref Points / Splines / Lights** | Ada (Seksi 1–3) | Tidak ada |
| **Struktur Spasial** | Octree rekursif (Seksi 6) | Daftar flat `object_count` sub-objek |
| **Penyimpanan Vertex** | 1 Global Vertex Buffer + offset strip | **Inline** di dalam setiap triangle strip |
| **Bounding Box (`Cube`)** | Per-node Octree | 1 trailer `Cube` (24 byte) tepat di **EOF** |
| **Animasi** | Objek digerakkan transform board | **Frame-swap** antar file `.MESH` terpisah (mis. `Hamster-Waiting`, `Hamster-Trot1..3`) |

> **Koreksi Dokumen RE Lama:** `docs/meshworld/MESH_BINARY_FORMAT.md` dan `reimpl/src/level/mesh_parser.c` sebelumnya keliru menduga `int32` pertama pada `.MESH` adalah nomor versi `1..5` (karena model memiliki 1 sampai 5 sub-objek) dan mengira terdapat data animasi/keyframe di dalam `.MESH`. Berdasarkan `MeshExport.cpp:239-263` dan verifikasi 33/33 file asli, nilai pertama tersebut adalah **`int32_t object_count`** (jumlah sub-objek renderable, berkisar 1–5 pada aset asli) dan tidak ada chunk animasi di dalam file `.MESH`.

---

## 2. Struktur Biner Lengkap `.MESH`

Little-endian, x86 32-bit, **tanpa magic bytes dan tanpa field versi**. Wajib dibaca menggunakan [`BinaryReader`](../src/core/BinaryReader.hpp) (ARM64-safe, bounds-checked, tanpa `fread`/`reinterpret_cast` ke `struct`).

```text
================================================================================
HEADER
================================================================================
[int32_t]  object_count              // Jumlah sub-objek renderable (>= 1; aset asli 1..5)

================================================================================
SUB-OBJECTS (object_count kali)
================================================================================
REPEAT object_count times:
  [int32_t]  name_length             // Panjang string TERMASUK NUL terminator (>= 1)
  [uint8_t]  name[name_length]       // Nama piece (mis. "Sphere01", "Hamster", "subobject1")

  [float[3]] pivot (x, y, z)         // Pivot dari 3DS Max (NodeEnumerator.cpp:243-245: x, y, z)

  // Material Block (76 byte tetap + opsional texture_filename — identik .MESHWORLD)
  [float[4]] ambient  (r, g, b, a)
  [float[4]] diffuse  (r, g, b, a)
  [float[4]] specular (r, g, b, a)
  [float[4]] emissive (r, g, b, a)
  [float]    power                   // Specular shininess exponent
  [int32_t]  has_reflection          // 0 atau 1 (aktif pada GlassBonus & GlassBonus-Smashed)
  [int32_t]  has_texture             // 0 atau 1
  IF has_texture != 0:
    [int32_t]  tex_name_length       // Panjang TERMASUK NUL
    [uint8_t]  tex_name[tex_name_length]  // Bare filename (mis. "HamsterBall.png")

  // Triangle Strips (vertex disimpan INLINE di dalam setiap strip!)
  [int32_t]  strip_count
  REPEAT strip_count times:
    [int32_t]  triangle_count        // Jumlah segitiga pada strip (>= 1)
    REPEAT (triangle_count + 2) times:
      // Vertex (32 byte — identik dengan .MESHWORLD Seksi 5)
      [float] x, y, z                // Posisi (D3D Left-Handed Y-up: Max x, z, y)
      [float] nx, ny, nz             // Normal (normalized, outward, D3D Y-up)
      [float] u, v                   // UV (D3D top-left: v = 1.0 - max_v)

================================================================================
TRAILER (24 byte tetap di EOF)
================================================================================
[float[3]] bounds_min (x, y, z)      // Cube::mCorner1 (MeshExport.cpp:255)
[float[3]] bounds_max (x, y, z)      // Cube::mCorner2
```

---

## 3. Koordinat, Winding Order, Material, & Animasi

### 3.1 Koordinat & Winding Order
Diverifikasi secara geometris (`RH_cross(v1 - v0, v2 - v0) · normal_avg`) pada seluruh **33** file `.MESH` (contoh: `Sphere.MESH` genap `+114/-0`, ganjil `+0/-74`; `8Ball.MESH` genap `+86/-0`, ganjil `+0/-60`; `Hamster-Trot1.MESH` genap `+194/-1`, ganjil `+0/-119`):
- **Sistem Koordinat:** Identik dengan `.MESHWORLD` — **Left-Handed Y-up** (`+X` kanan, `+Y` atas, `+Z` maju). Vertex posisi & normal sudah dikonversi oleh exporter (`NodeEnumerator.cpp:172-183`).
- **Catatan Pivot:** `NodeEnumerator.cpp:243-245` menulis `aPivotPoint` dalam urutan `(x, y, z)` mentah dari 3DS Max tanpa swap Y↔Z. Karena vertex sudah berada di world/object space hasil `aWorldMatrix.PointTransform(aVertex)` (`NodeEnumerator.cpp:142`), rendering langsung memakai koordinat vertex; field `pivot` disimpan sebagai metadata.
- **Konversi Strip → Triangle List:** Sama persis dengan `.MESHWORLD`:
  - Untuk setiap strip dengan `N = triangle_count`, baca `N + 2` vertex inline ke buffer vertex sub-objek mulai dari `base`.
  - Segitiga genap (`t % 2 == 0`): `(base + t, base + t + 1, base + t + 2)`
  - Segitiga ganjil (`t % 2 == 1`): `(base + t, base + t + 2, base + t + 1)`
  - Front-facing di OpenGL ES 3.0 (dengan matriks proyeksi LH→GL-NDC): **`glFrontFace(GL_CW)` + `glCullFace(GL_BACK)`**.

### 3.2 Animasi & Material Khusus
- **Frame-Swap Animation:** Karakter hamster tidak memakai skeletal animation di dalam `.MESH`. Engine memuat 4 pose terpisah (`Hamster-Waiting.MESH`, `Hamster-Trot1.MESH`, `Hamster-Trot2.MESH`, `Hamster-Trot3.MESH`, masing-masing tepat `314` triangle) ke slot `App+0x250..0x25C` dan menukar mesh aktif sesuai kecepatan bola. Hal serupa berlaku untuk `Sphere.MESH` → `SphereBreak1.MESH` / `SphereBreak2.MESH`, `GlassBonus.MESH` → `GlassBonus-Smashed.MESH`, `DawgShoe.MESH` / `DawgShoe2.MESH`, dan `SawFace.MESH` / `SawFace2.MESH`.
- **Reflection Flag (`has_reflection == 1`):** Digunakan oleh `GlassBonus.MESH` dan `GlassBonus-Smashed.MESH` untuk efek pantulan kaca/env-map.
- **File `*.cached`:** File `.cached` yang menyertai model di `Meshes/` adalah cache runtime milik `Hamsterball.exe` dan tidak dibutuhkan oleh native port.

---

## 4. Audit Tekstur & Inventaris Lengkap 33 File `.MESH` Asli

Hasil audit seluruh **33** file `.MESH` di `originals/installed/extracted/Meshes/`:
- **Exact-EOF Parse:** **33 / 33** lulus (`0` gagal).
- **Tekstur Unik:** **17** nama file:
  - **13** cocok persis (*exact case*) di `Textures/`.
  - **2** butuh resolusi *case-insensitive*: `glass.png` → `Glass.png` (`MagnifyingGlass.MESH`), `tenbonus.png` → `TenBonus.png` (`GlassBonus.MESH`, `GlassBonus-Smashed.MESH`).
  - **2** tekstur tidak ada di distribusi asli **hanya pada 2 model beta yang tidak dipakai game** (keduanya tidak pernah dimuat `App_ResourceLoader` dan tidak memiliki file `.cached`):
    - `Eye.MESH` → `PurpleEye.png` *(unused beta model)*
    - `Mouse.MESH` → `Hamm.png` *(unused beta model)*
  - Seluruh **31/31 model `.MESH` aktif di dalam game** memiliki **0 tekstur hilang**.

### Ringkasan Sampel Utama Model `.MESH`

| File `.MESH` | Ukuran | Sub-Objects | Strips | Vertices | Triangles | Refl | Tekstur | Kegunaan |
|---|---:|---:|---:|---:|---:|---:|---|---|
| `Sphere.MESH` | 10.181 B | 1 | 59 | 306 | 188 | 0 | `HamsterBall.png` | Bola hamster utama (radius 25–26) |
| `Hamster-Waiting.MESH` | 18.492 B | 1 | 122 | 558 | 314 | 0 | `Hamster.jpg` | Hamster pose diam |
| `Hamster-Trot1..3.MESH` | ~18 KB | 1 | 112–122 | 538–558 | 314 | 0 | `Hamster.jpg` | 3 frame animasi lari hamster |
| `8Ball.MESH` | 7.675 B | 1 | 42 | 230 | 146 | 0 | `8Ball.png` | Bola musuh (BadBall) |
| `FunBall.MESH` | 7.677 B | 1 | 42 | 230 | 146 | 0 | `FunBall.png` | Bola arena |
| `Sawblade.MESH` | 6.723 B | 1 | 60 | 198 | 78 | 0 | `sawblade.png` | Pisau gergaji |
| `Chomper.MESH` | 27.547 B | 2 | 148 | 835 | 539 | 0 | *(material color)* | Musuh Chomper |
| `HammyJudge.MESH` | 33.296 B | 4 | 207 | 1.000 | 586 | 0 | `Hamster.jpg` | Hakim Expert Race |
| `MagnifyingGlass.MESH` | 34.329 B | 5 | 247 | 1.024 | 530 | 0 | `glass.png` | Kaca pembesar Sky Race |
| `GlassBonus.MESH` | 1.186 B | 2 | 9 | 28 | 10 | 1 | `tenbonus.png` | Bonus +10 kaca |
| `GlassBonus-Smashed.MESH` | 7.162 B | 3 | 64 | 204 | 76 | 1 | `SmashGlass.png`, `tenbonus.png` | Bonus kaca pecah |
| **Total 33 file `.MESH`** | — | **49** | **2.192** | **10.969** | **6.585** | — | **17 unik (0 hilang pada 31 aktif)** | — |

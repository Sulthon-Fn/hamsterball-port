# Milestone 2 Technical Specification — Ball Physics, Collision, Input Mapper, Follow Camera, & Ball/Hamster Visuals

> **Status:** Draft untuk tinjauan sebelum implementasi C++20 (`port/src/physics/`, `port/src/input/`, `port/src/camera/`).  
> **Source of Truth:** Seluruh alamat fungsi, offset struct, dan konstanta di bawah ini diverifikasi langsung dari dokumen RE (`docs/physics/`, `docs/input/`, `docs/rendering/`, `docs/agent-knowledge/`, `docs/SWEAT_MODE.md`, `docs/ODD_SHRINK_GROW_MECHANIC.md`) serta dekompilasi Ghidra mentah (`analysis/ghidra/decompilations/`) dari `Hamsterball.exe` (PE32 i386, Athena Engine) dan inspeksi biner aset asli di `originals/installed/extracted/`.  
> **Kepatuhan Arsitektur (`port/docs/ARCHITECTURE.md`):** Pure C++20 + SDL3 + OpenGL ES 3.0, tanpa Windows API/DirectX/BASS, dan **tanpa physics engine pihak ketiga** (Bullet/PhysX/Jolt).

---

## Daftar Isi

1. [Konstanta & Rumus Fisika Bola](#1-konstanta--rumus-fisika-bola)
2. [Algoritma Collision & Raycasting `.MESHWORLD`](#2-algoritma-collision--raycasting-meshworld)
3. [Pemetaan Input DirectInput & Desain `InputMapper` SDL3](#3-pemetaan-input-directinput--desain-inputmapper-sdl3)
4. [Logika `FollowCamera` & Spline `CameraLocus`](#4-logika-followcamera--spline-cameralocus)
5. [Transformasi Visual `Sphere.MESH` & `Hamster-*.MESH`](#5-transformasi-visual-spheremesh--hamster-mesh)
6. [Struktur Modul & Rencana Pengujian Headless M2](#6-struktur-modul--rencana-pengujian-headless-m2)

---

## 1. Konstanta & Rumus Fisika Bola

### 1.1 Fixed Timestep & Tick Rate

Dari dekompilasi `App_Ctor` (`0x0046DC40`) dan `App_Run` (`0x0046BD80`):

| Parameter | Offset `App` | Nilai Asli | Makna |
|-----------|--------------|------------|-------|
| `target_tps` | `App+0x16C` (`param_1[0x5B]`) | `100` | Fixed simulation rate **100 Hz** (`tick_ms = 1000 / 100 = 10 ms`) |
| `dt` fisika | argumen `Ball_AdvancePositionOrCollision` | `0.01f` | Langkah waktu tetap **10 ms** (`1 / 100 s`) |
| `target_fps` | `App+0x170` (`param_1[0x5C]`) | `75` (`0x4B`) | Cap render asli 75 Hz (`13 ms`) |
| Max catch-up | `App_Run` (`local_78`, `1000 ms`) | `10` tick / `1000 ms` | Batas maksimum substep agar tidak terjadi *spiral of death* |

> **Catatan Discrepancy Dokumen Lama:** Beberapa dokumen RE awal mengestimasi 25 FPS atau 60 FPS saat mengonversi jumlah frame ke detik. Dekompilasi mentah `App_Ctor_0x0046dc40.c` membuktikan `App+0x16C = 100` adalah satu-satunya inisialisasi tick rate di seluruh biner, dan `Ball_AdvancePositionOrCollision` selalu memakai `dt = 0.01f` (sejalan dengan `alpha += 0.01` → 1,0 detik fade-in dan `stun_timer = 150` → 1,5 detik bintang pusing). Di port C++20, simulasi wajib berjalan dengan **fixed-timestep accumulator 100 Hz (`kFixedDt = 0.01f`)** dan interpolasi render (`alpha_interp`) untuk layar 60/90/120/144 Hz Desktop & Android.

### 1.2 Dimensi Bola & Parameter Default

Game membedakan dua level inisialisasi: `Ball_ctor2` (`0x004039E0`) untuk konstruksi dasar, lalu `Ball_InitPhysicsDefaults` (`0x00405100`) / `Scene_SpawnBallsAndObjects` untuk parameter runtime:

| Parameter | Offset | Player Normal | Odd Race Shrunk (`E:SHRINK`) | 8-Ball / AI (`BadBall`) | Catatan |
|-----------|--------|---------------|------------------------------|-------------------------|---------|
| `radius` | `Ball+0x284` | **`26.0f`** | **`13.0f`** | **`35.0f`** | `Ball_ctor2` = `27.0f`; `Ball_Grow` = `26.0f`; `Ball_InitPhysicsDefaults` (8-Ball) = `35.0f` |
| `max_speed` / `physics_scale` | `Ball+0x188` | **`5.0f`** (atau `6.0f`) | **`2.5f`** | **`6.0f`** | `Ball_Shrink` set `2.5f`, `Ball_Grow` set `5.0f` |
| `speed_scale` | `Ball+0x18C` | `1.0f` | `1.0f` | `1.0f` | Pengali global perubahan kecepatan |
| `gravity_scale` | `Ball+0x278` | **`0.5f`** | `0.5f` | `0.5f` | Pengali percepatan gravitasi |
| `friction_damping` | `CM+0xC68` | **`0.555f`** | `0.555f` | `0.555f` | Dari `Ball_InitBattleMode` (`0x00456CD0`) |
| `max_speed_limit` | `CM+0xC70` | **`1000.0f`** | `1000.0f` | `1000.0f` | Hard velocity clamp pada `CollisionMesh` |
| `gravity_strength` | `CM+0xC78` | **`25.0f`** | `25.0f` | `25.0f` | Diisi ulang oleh `Ball_Update` dengan `ball.radius` setiap tick |
| `max_iterations` | `CM+0xC60` | **`3`** | `3` | `3` | Batas iterasi *slide-and-collide* per tick |

### 1.3 Arsitektur Dua Kecepatan & Tiga Bidang Gravitasi

Berbeda dari simulasi Euler naif, Athena Engine memisahkan dua vektor kecepatan:
1. **Ephemeral Force Accumulator (`Ball+0x170..0x178`):** Diisi oleh input (`Ball_ApplyForceV2`), tumbukan bola-bola, dan event; dibaca lalu **direset ke `(0,0,0)`** di awal setiap tick `Ball_Update`.
2. **Persistent Physics Velocity (`CollisionMesh+0xCA4..0xCAC`):** Dipertahankan antar-frame dan diintegrasikan oleh `Ball_AdvancePositionOrCollision` (`0x004564C0`). Setelah resolusi tabrakan, kecepatan aktual diturunkan dari selisih posisi `vel = new_pos - prev_pos` (mencegah hilangnya momentum secara tiba-tiba saat tepi bola menyenggol pinggir lantai di udara).

**Tiga Bidang Gravitasi (`Ball+0x748`, `gravity_plane`):**

| Nilai | Mode / Level | Vektor Gravitasi (`CM+0xC8C..0xC94`) | Up Vector | Rumus Facing `atan2` |
|-------|--------------|--------------------------------------|-----------|----------------------|
| `0` | Standar (semua race normal) | `(0, -1, 0)` | `(0, +1, 0)` | `atan2(dx, dz)` |
| `1` | Miring sumbu-X (**Up Race**, `E:GRAVITY(X)`) | `(-1, 0, 0)` | `(+1, 0, 0)` | `atan2(-dy, dz)` |
| `2` | Bidang-Z (**Odd Race**, `E:GRAVITY(Z)`) | `(0, 0, +1)` | `(0, 0, -1)` | `atan2(dx, dy)` |

### 1.4 Pipeline Integrasi Fisika Per-Tick (`Ball_Update` `0x00405E00` & `Ball_AdvancePositionOrCollision` `0x004564C0`)

Urutan eksekusi wajib dipertahankan agar perilaku *momentum*, *slope climbing*, dan *bounce* identik dengan biner asli:

1. **Timer Decay & Status Update:** Kurangi `impact_count (+0x2F0)`, `dizzy_immunity_timer (+0x2F4)`, `no_control_timer (+0x808)`, `water_timer (+0x2D8)`, `stun_timer (+0x300)`. Jika `is_stunned (+0x2F9) != 0`, naikkan `alpha (+0x2FC) += 0.01f`; saat `alpha > 1.0f`, set `alpha = 1.0f` dan `is_stunned = 0`.
2. **Consume Force Accumulator:** Salin `input_vel = ball.force_accum`, lalu nolkan `ball.force_accum = (0,0,0)`. Simpan `prev_pos = ball.pos`.
3. **Add Input & Velocity Clamp (`Ball_AdvancePositionOrCollision` Phase 2):**
   ```cpp
   if (length_sq(input_vel) > 0.0f) {
       float old_speed = length(vel);
       vel += input_vel;
       float new_speed = length(vel);
       if (new_speed > cm.max_speed_limit) {
           float cap = std::max(old_speed, cm.max_speed_limit);
           vel = normalize(vel) * cap;
       }
   }
   ```
4. **Damping (`Ball_AdvancePositionOrCollision` Phase 3):**
   ```cpp
   float damping = (1.0f - dt) + (1.0f - cm.friction_damping) * dt;
   // Dengan dt = 0.01f, friction_damping = 0.555f -> damping = 0.99445f per tick
   vel *= damping;
   ```
5. **Swept-Sphere Move & Collision Resolution (Phase 4):** Panggil solver `CollisionMesh_Detect` (`0x00456890`, hingga `3` iterasi) terhadap `SpatialTree` level + `CollisionNode` (bola lain). Jika `tar_flag != 0` atau `is_stunned != 0`, override `new_pos = prev_pos` (posisi terkunci).
6. **Gravity Application (Phase 5):**
   ```cpp
   // Menggunakan konstanta damping gravitasi _DAT_004CF3F0 = 0.95f dan cm.roll_friction (+0xC64)
   float grav_dt = dt * cm.roll_friction;
   float grav_damp = dt * 0.95f;
   vel += cm.gravity_dir * (grav_dt + grav_damp);
   ```
   *(Catatan: Pada implementasi port M2, kita akan memverifikasi rasio tepat `cm.roll_friction` terhadap skala unit `.MESHWORLD` di Beginner Race (`Level1.MESHWORLD`) melalui skrip uji headless agar waktu jatuh dan kecepatan terminal cocok dengan target medali `RaceData.xml`.)*
7. **Two-Pass Collision Response & Two-Regime Climbing (Sweat Mode):**
   - **Pass 1 (Check):** Update LGP (`ball+0x2DC..0x2E4`) pada setiap hit `type == 2`; cek `bounce_count > 1 && death_pending == 0` → `Ball_ApplyTrajectory`; proses dorongan & skor `type == 1` (ball-ball).
   - **Pass 2 (Friction, Sweat, & Slope Climb):**
     - Kondisi berhenti loop refleksi: `dot(normalize(reflected_vel), gravity_dir) >= -0.01f` (`_DAT_004CF4E0`).
     - **Regime 1 — Speed Climbing (grounded, `normal_sum == 0.0`):**
       - Pengali Pass 1 = `0.5` (**double** `0x4CF3E0`), Pass 2 = `1.5` (**double** `0x4CF458`).
       - Kecepatan minimum grounded = `1.25f` (`0x4CF434` / double `0x4CF4D0`).
       - Sudut tanjakan maksimum tanpa slip: $\arctan(0.5 \times 1.5) = 36.87^\circ$.
     - **Regime 2 — Sweat / Grip Climbing (airborne di lereng curam):**
       - Jika `computed_force < 0.25` (**double** `0x4CF440`) saat tidak grounded penuh: set `sweat_flag (+0x260) = 1`, `target_speed = 0.25f` (`0x4CF380`).
       - Gaya kecil (`0.25`) mencegah bola terpental lepas dari dinding sehingga refleksi lembut memungkinkan bola memanjat lereng hingga **~90°** secara perlahan.
       - `sweat_flag` bersifat persisten antar-frame dan hanya dihapus pada Pass 2 saat `target_speed > ball.max_speed`.
       - Jika `is_shrunk != 0`, `target_speed *= 0.25f` (`0.0625f` di lereng).
8. **Display & Camera Smooth Target Update:** Hitung delta `dp = new_pos - prev_pos`, update `display_pos`, facing yaw, trot anim, dan spin/centrifuge hamster.

### 1.5 Pengali Gaya per Permukaan & Status (`Ball_ApplyForceV2` `0x004016F0`)

**Guard (semua harus lolos agar gaya input/dorongan diterima):**
- `is_stunned (+0x2F9) == 0`
- `force_disable (+0x2CC) == 0` (diset oleh `N:TARPIT` dan vacuum)
- `no_control_timer (+0x808) == 0` (diset oleh `N:NOCONTROL = 10`, `E:JUMP = 10`, `E:CATAPULTBOTTOM = 1000`)
- `impact_count (+0x2F0) < 81` (`0x51`; saat `100..81` kontrol diblokir total)

**State Multipliers (diterapkan berurutan pada `magnitude`):**

| Kondisi | Offset | Konstanta | Nilai | Efek |
|---------|--------|-----------|-------|------|
| `impact_count != 0` (`1..80`) | `+0x2F0` | `0x4CF380` (float) | **`0.25f`** | Kekuatan kontrol tinggal 25% pasca-dizzy/impact |
| `in_tube` / `respawn_state` | `+0x324` | `0x4CF378` (float) | **`0.0f`** | Nol total — tidak bisa dikendalikan di dalam pipa/respawn |
| `on_ice` / `alt_mode` | `+0xC5C` | `0x4CF374` (float) | **`0.20f`** | 20% traksi pada es (skala arah tambahan `0x4CF370` / `0x4CF3E8 = 6.0f`) |
| `is_shrunk` (Odd Race) | `+0xC4C` | `0x4CF36C` (float) | **`0.75f`** | 75% kekuatan input saat mengecil (+ clamp `0.25×` pada max speed) |

**Permukaan & Hazard Khusus:**
- **`N:TARPIT`:** Menyetel `force_disable (+0x2CC) = 1` secara permanen, menghapus status grounded, mengunci posisi bola di tempat, memblokir `N:GOAL`, menempelkan `Sphere+Tar.MESH`, dan memicu shatter/respawn saat timer habis.
- **`N:WATER`:** Menyetel `in_water (+0x2D5) = 1` dan `water_timer (+0x2D8) = 10` tick (otomatis pulih ketika keluar dari kontak air; catatan: pada game asli `N:WATER` adalah permukaan padat ber-splash, sedangkan buoyancy transparan di `reimpl/src/physics/water_physics.c` adalah mod kustom dan **bukan** perilaku vanilla).
- **`E:JUMP`:** Jika cooldown `< 1`: beri gaya vertikal `0.025f`, cooldown `10` tick, `no_control_timer = 10` tick, +200 poin.
- **`E:TRAJECTORY<X><Y><Z>`:** Menulis vektor arah langsung ke `CollisionMesh+0xCA4..0xCAC`.

### 1.6 Ball-Ball Collision Response (`Ball_Update` `0x406C90–0x407100`)

Untuk setiap entri `type == 1` (`source_ref == CollisionNode`):
```cpp
vec3 dir = (this_ball.pos - other_ball.pos) * 0.025f; // _DAT_004CF520
float mag = length(dir);
float scale = (mag > 0.0f && mag < 3.0f) ? (3.0f / mag) : 1.0f; // _DAT_004CF418 = 3.0f
other_ball.ApplyForce(-dir.x * scale, -dir.z * scale, -dir.y * scale, 1.0f);
this_ball.ApplyForce(  dir.x * scale,  dir.z * scale,  dir.y * scale, dir.x * scale);
// Jika other.radius < this.radius * 0.7 (double 0x4CF508):
//   trigger bounce/shatter callback (vtable[8]) pada bola yang lebih kecil + 500 poin
```

### 1.7 State Machine: Dizzy, Shatter, Fall-Off, & LGP Respawn

```mermaid
stateDiagram-v2
    [*] --> Active
    Active --> Dizzy : "Pass2: speed >= 0.03 & >= 0.1 (bounce_count 0->1->2) & death_pending==0"
    Dizzy --> Terminal : "Ball_ApplyTrajectory: vel*=0.5, impact_count=100, death_pending=1"
    Active --> Terminal : "Type-5 depth > 1.0 (!shrunk) OR E:LIMIT*"
    Terminal --> Shattered : "Stopped moving on primary axis OR wrong-dir wall hit (Ball_FallDeath)"
    Active --> Shattered : "Breaker/Bonkbash (Ball_Shatter) OR E:SWALLOW OR Viewport OOB (>50px)"
    Shattered --> RespawnStun : "Ball_FindClosestRespawnPoint (via LGP + SAFESPOT height gate)"
    RespawnStun --> Active : "alpha 0->1 (+0.01/tick = 100 ticks); stars end at stun_timer=0 (150 ticks)"
```

1. **Bounce Dizzy (`Ball_ApplyTrajectory` `0x00403750`):**
   - Pass 2 dapat menaikkan `bounce_count (+0x2EC)` dari `0 → 1 → 2` **dalam satu frame** bila:
     - `collision_speed >= 0.03` (**double** `0x4CF4E8`) dan raycast membuktikan jarak `> ball.radius * 3.0f` (`0x4CF418`) dan `dizzy_immunity_timer == 0` → `bounce_count = 1`.
     - `bounce_count != 0 && !is_shrunk && collision_speed >= 0.1` (**double** `0x4CF308`) → `bounce_count = 2`.
   - Pada Pass 1 frame berikutnya, jika `bounce_count > 1 && death_pending == 0`: jalankan `Ball_ApplyTrajectory` → potong kecepatan `×0.5f` (`0x4CF3F0`), skala Y `×1.25f` (`0x4CF434`), set `impact_count = 100` (19 tick lockout penuh + 81 tick tenaga 25%), set `death_pending = 1`, set `has_trajectory (+0x14D) = 1` (mereset `bounce_count = 0` di frame berikutnya), dan naikkan counter *Dizzied Balls*.
   - Jika `collision_speed > 1.0f` (`0x4CF310`), Pass 2 langsung menyetel `death_pending = 1` sehingga `Ball_ApplyTrajectory` dilewati (jatuh keras langsung menuju *shatter*, bukan *dizzy*).
   - **`E:NODIZZY<TIME>N</TIME>`:** Memanggil `Ball_DizzyImmunity` (`0x00402400`) → `bounce_count = 0`, `dizzy_immunity_timer = max(current, N)`.
2. **Fall-Off & Shatter Player (BUKAN timer!):**
   - **Koreksi Penting:** `Ball_FallUpdate` (`0x00408830`) dan timer `ball+0xC60` (`1.0f`, `-0.02/tick`) **HANYA untuk Bad Ball / AI**, bukan player ball.
   - Player ball yang jatuh melampaui tepi menerima entri `type == 5` dengan `depth > 1.0f` → set `death_pending (+0x2E9) = 1` dan cek batas viewport layar `[-50, width+50] × [-50, height+50]` (jika keluar layar → `needs_respawn (+0x2E8) = 1`).
   - Saat `death_pending == 1`, player ball hancur (`Ball_FallDeath`, vtable[8] `0x00409480`) ketika **berhenti bergerak / berbalik arah pada sumbu gravitasi utama** (misal menghantam lantai di bawah atau berhenti di puncak pantulan) — memunculkan pecahan `SphereBreak1/2.MESH` + partikel, lalu menyetel `needs_respawn (+0x2E8) = 1`.
   - `Ball_Shatter` (`0x00408D70`) dipicu khusus oleh penghancur arena (`Breaker` / `Bonkbash`), memecah bola menjadi 3 fragmen `Ball_Split`.
3. **LGP Respawn (`Ball_FindClosestRespawnPoint` `0x00405190`):**
   - Setiap tumbukan `type == 2` menyimpan posisi bola ke **Last Grounded Position (LGP)** (`ball+0x2DC..0x2E4`).
   - Saat respawn, sistem mencari `SAFESPOT` terdekat dari **LGP** (bukan posisi jatuh terakhir!) dengan syarat tinggi (*height gate*):
     $$\text{lgp\_y} - (\text{radius} + 2.0) < \text{safespot.y}$$
   - Memindahkan bola ke `SAFESPOT`, mereset velocity, `death_pending = 0`, `bounce_count = 0`, `needs_respawn = 0`, lalu menyetel stun respawn: `is_stunned = 1`, `show_stars = 1`, `alpha = 0.0f`, `stun_timer = 150`.

### 1.8 Tabel Pitfall Konstanta Double-as-Float (`.rdata`)

Ghidra sering menampilkan instruksi x87 `QWORD` (`DC` opcode) sebagai `float` 4-byte (yang 4 byte rendahnya `00 00 00 00` = `0.0f`). Nilai 8-byte `double` yang telah terverifikasi:

| Alamat VA | Tipe Asli | Nilai Benar | Penggunaan |
|-----------|-----------|-------------|------------|
| `0x004CF308` | `double` | **`0.1`** | Threshold bounce ke-2 (`bounce_count` 1→2) & step slider opsi |
| `0x004CF3E0` | `double` | **`0.5`** | Pass 1 climbing force multiplier |
| `0x004CF440` | `double` | **`0.25`** | Airborne slope threshold (pemicu `sweat_flag`) |
| `0x004CF458` | `double` | **`1.5`** | Pass 2 climbing force multiplier |
| `0x004CF4D0` | `double` | **`1.25`** | Grounded minimum speed threshold |
| `0x004CF4E8` | `double` | **`0.03`** | Threshold bounce ke-1 (`bounce_count` 0→1) |
| `0x004CF4F8` | `double` | **`2.0`** | Death position-delta check (catatan: di 4-byte terbaca `0.0`) |
| `0x004CF508` | `double` | **`0.7`** | Rasio radius tumbukan bola-bola untuk skor/bump |
| `0x004CF518` | `double` | **`-0.5`** | Dot-product threshold untuk pemilihan suara tumbukan |
| `0x004D03A8` | `double` | **`0.1`** | Mouse force baseline offset |
| `0x004D03B0` | `double` | **`0.16`** | Mouse force sensitivity slope |
| `0x004D0250` | `float` | **`-1.0f`** | `Ball_GetInputForce` tombol Kiri (`DIK_LEFT`) & sentinel no-hit (bukan `-0.5f`!) |

---

## 2. Algoritma Collision & Raycasting `.MESHWORLD`

### 2.1 Sumber Geometri Kolisi

Dari `SPEC_M1.md` dan `EVENT_PLANES.md`:
- Geometri kolisi berasal dari objek di `.MESHWORLD` / `.COL`:
  - Objek tanpa prefiks: visual-only (kecuali mesh lantai/dinding statis `.MESHWORLD` yang masuk pohon kolisi level).
  - Prefiks **`N:`** (`interactive = 1`, `no_render = 0`): dirender **dan** memicu event kolisi (`N:GOAL`, `N:WATER`, `N:TARPIT`, `N:NOCONTROL`, `N:TRAPDOOR`, `N:MACE`, `N:MOUSETRAP`).
  - Prefiks **`E:`** (`interactive = 1`, `no_render = 1`): **tidak dirender**, hanya volume pemicu kolisi (`E:JUMP`, `E:LIMIT*`, `E:NODIZZY`, `E:SHRINK`, `E:GROW`, `E:TRAJECTORY`, `E:SAFESWITCH`, `E:SWALLOW`, `E:ACTION`, `E:PIPEBONK`).
- Setiap triangle kolisi menyimpan 3 posisi vertex `(v0, v1, v2)`, normal bidang `n = normalize((v1 - v0) × (v2 - v0))`, serta referensi ke nama/material objek induk untuk event dispatch.

### 2.2 Broad-Phase: Octree `SpatialTree` & Swept AABB

1. **Konstruksi `SpatialTree`:**
   - Octree dibagi hingga `max_depth = 6`, ukuran leaf minimum `leaf_size = 0.1f`, faktor pembagian batas `scale = 0.9f`.
   - Di `.MESHWORLD` Section 6, struktur octree sudah tersedia atau dapat dibangun ulang dari triangle kolisi level saat pemuatan level (sehingga bisa menangani baik mesh statis maupun objek dinamis seperti `Tipper`, `Trapdoor`, `Lifter`).
2. **Query AABB (`AABB_FromSphere` `0x00477330`):**
   ```cpp
   vec3 p0 = origin;
   vec3 p1 = origin + vel;
   vec3 pad = vec3(radius + 0.01f);
   aabb.min = min(p0, p1) - pad;
   aabb.max = max(p0, p1) + pad;
   ```
3. **Traversal (`Collision_TraverseSpatialTree` `0x00465EF0`):**
   - Menelusuri node octree secara rekursif yang berpotongan dengan `aabb`.
   - Pada leaf node, menyaring kandidat triangle menggunakan uji AABB-vs-triangle (`AABB_TriangleIntersect` `0x00458220`).

### 2.3 Narrow-Phase: Swept-Sphere vs Triangle (`SpatialTree_TestFace` `0x00463E20`)

Athena Engine menjalankan uji *swept-sphere* dalam **ruang ternormalisasi radius = 1.0** (`p_norm = p / radius`, `v_norm = vel / radius`):

1. **Plane Intersection (TANPA Backface Culling!):**
   - Hitung jarak bertanda dari pusat bola ke bidang segitiga: $d = (p - v_0) \cdot \mathbf{n}$.
   - **Kritis:** Engine **tidak** melakukan backface culling. Ia menggunakan jarak absolut $|d| \le 1.0$ (untuk deteksi awal/overlap) dan memilih normal menghadap bola ($\mathbf{n}_{\text{eff}} = (d < 0) ? -\mathbf{n} : \mathbf{n}$).
   - **Velocity Gate:** Lewati segitiga hanya jika bola bergerak **menjauhi** permukaan (`dot(vel, n_eff) > 0`). Bila `dot(vel, n_eff) <= 0` (termasuk sliding di mana `dot ≈ 0`), segitiga tetap diproses!
2. **Time of Impact ($t \in [0, 1]$):**
   - Jika bola belum menembus bidang ($|d| > 1.0$), hitung waktu sentuh bidang:
     $$t_0 = \frac{1.0 - d}{\mathbf{v} \cdot \mathbf{n}}, \quad t_1 = \frac{-1.0 - d}{\mathbf{v} \cdot \mathbf{n}}$$
     Ambil interval $[t_{\min}, t_{\max}]$ yang berpotongan dengan $[0, 1]$.
   - Hitung titik kontak di bidang $q = p + t_0 \mathbf{v} - \mathbf{n}_{\text{eff}}$, lalu uji *point-in-triangle* (barycentric / same-side cross product).
   - Jika titik di luar interior segitiga, uji sweeping sphere terhadap **3 vertex** dan **3 edge** (persamaan kuadrat ray-vs-sphere & ray-vs-cylinder) untuk mendapatkan $t$ terkecil yang valid.
3. **Multi-Iteration Slide-and-Collide (`CollisionMesh_Detect` `0x00456890`):**
   - Maksimum `cm.max_iterations = 3` iterasi per tick:
     - Cari tabrakan dengan $t$ terkecil di seluruh kandidat `SpatialTree` dan `CollisionNode` (bola lain).
     - Jika tidak ada hit → pindahkan bola ke `pos + remaining_vel`, tambahkan entri `type == 5` (penetration/fall distance) bila melampaui tepi/tidak ada lantai, selesai.
     - Jika ada hit: majukan bola hingga `pos + t * remaining_vel - epsilon * n`, catat `CollisionEntry` (`type 1` atau `type 2`) ke list, proyeksikan sisa kecepatan ke bidang singgung (*sliding plane*) untuk iterasi berikutnya, dan hentikan bila `dot(reflected_vel, gravity_dir) >= -0.01f`.
4. **3 Tipe `CollisionEntry` (ukuran asli `0x68` byte):**
   - **Type `1` (Ball-Ball):** Asimetris per-evaluasi (hanya masuk ke list bola yang sedang di-update, namun resolusi langsung memperbarui `CollisionMesh.vel` kedua bola).
   - **Type `2` (Wall / Floor):** Kontak geometri level; memperbarui LGP (`ball+0x2DC..0x2E4`), refleksi kecepatan, gesekan permukaan, serta memicu 2-tier event dispatcher (`Level/ArenaHandler` → `DispatchCollisionEvents`).
   - **Type `5` (No-Hit / Edge Depth):** Mencatat kedalaman penetrasi/jatuh pada `+0x54`; memicu `death_pending` (`> 1.0f`), deteksi bounce dizzy (`>= 0.03` & `>= 0.1`), serta pemotongan spin saat jatuh.

### 2.4 Raycasting (`Mesh_FindClosestCollision` `0x00465D90`)

- **Cara Kerja Asli:** Membangun sweep sepanjang arah ray yang di-clamp ke `1000.0` unit lalu didamp `dt = 0.01, friction = 0.555` → panjang efektif **~994 unit**.
- **Semantik Parameter `max_dist`:** Di biner asli, parameter tersebut sebenarnya adalah **radius sphere broad-phase** (harus diisi `ball.radius + 0.5f`). Jika tidak kena apa pun, ia mengembalikan titik ujung ~994 unit dari origin (bukan origin).
- **Penggunaan Wajib di Port M2:**
  1. **Spawn Y Probe (`07-REIMPL-LESSONS.md`):** Jangan pernah spawn bola mentah-mentah di `START.y + radius` (contoh: `Level3` `START1-1` di `Y = -85.4` berada di udara). Lakukan raycast ke bawah sepanjang `gravity_dir` dari marker `START` dan tempatkan bola di `hit.y + radius`.
  2. **Ground & Edge-Hang Check:** Raycast ke bawah dari `ball.pos` untuk mengecek apakah bola melampaui tepi (`distance > ball.radius * 3.0f` pada deteksi dizzy) dan penempatan shadow decal.
  3. Di C++20, kita menyediakan API bersih `std::optional<RaycastHit> Raycast(const Ray& ray, float max_dist, float probe_radius = 0.0f)` agar tidak membingungkan seperti quirks pointer/endpoint biner asli.

---

## 3. Pemetaan Input DirectInput & Desain `InputMapper` SDL3

### 3.1 Pipeline Input Asli (3 Tahap Terverifikasi)

```
Ball_GetInputForce (0x46EC30)       --> 2D screen-space raw force (fx, fy)
  └─> Board_GetInputForce3D (0x41A9A0) --> agregasi slot, unproject 2D->3D via kamera, normalize * force_scale
        └─> Ball_ApplyForceV2 (0x4016F0) --> cek guard, terapkan state multiplier, akumulasi ke Ball+0x170..0x178
```

#### Tahap 1: `Ball_GetInputForce` (`0x0046EC30`) & `KeyboardDevice_Ctor` (`0x0046E250`)

Verifikasi terhadap dekompilasi mentah `KeyboardDevice_Ctor_0x0046e250.c` dan `Ball_GetInputForce_0x0046ec30.c` membuktikan pemetaan tombol dan sumbu yang tepat:

| Mode | Sumber | Pemetaan Mentah | Catatan Terverifikasi |
|------|--------|-----------------|-----------------------|
| **1 — Keyboard** | 4 tombol DIK (`+0x50C` Up=`DIK_UP`, `+0x510` Down=`DIK_DOWN`, `+0x514` Left=`DIK_LEFT`, `+0x518` Right=`DIK_RIGHT`) | Left=`-1.0f` (`_DAT_004D0250`), Right=`+1.0f`, Up=`-1.0f`, Down=`+1.0f` | **Koreksi:** `_DAT_004D0250` adalah `-1.0f` untuk **Left** (bukan `-0.5f` untuk Up). Tidak ada tombol jump atau brake terpisah! |
| **2 — Mouse** | `GetCursorPos` vs pusat layar `(w/2, h/2)` | `fx = cursor.x - cx`, `fy = cursor.y - cy`; recenter jika `App+0x15A != 0` | Menggunakan offset piksel dari tengah layar (ekivalen relative mouse delta di SDL3 `SDL_SetWindowRelativeMouseMode`). |
| **4–7 — Gamepad** | 4 slot DirectInput (`+0x10C`, `+0x110`) | `(axis_x / 100, axis_y / 100)` lalu `NormalizeAndScale(1.0f)` | Dinormalisasi ke lingkaran satuan. |

#### Tahap 2: `Board_GetInputForce3D` (`0x0041A9A0`) — Skala & Proyeksi Kamera

1. Memilih perangkat dengan magnitudo 2D terbesar `hypot(fx, fy)` dari slot kontrol pemain; menandai `is_mouse = (mode == 2)`.
2. Memproyeksikan titik layar `(cx, cy)` dan `(cx + fx, cy + fy)` ke ruang dunia 3D melalui matriks kamera aktif, mengambil selisih vektornya, lalu **menormalisasi** menjadi vektor arah satuan 3D $\hat{\mathbf{d}}$ pada bidang gerak (tegak lurus `gravity_dir`).
3. Mengalikan $\hat{\mathbf{d}}$ dengan `force_scale`:
   - **Keyboard & Gamepad:** `force_scale = 0.12f` (`0x004D03B8`).
   - **Mouse:**
     $$\text{force\_scale} = \text{mouse\_sensitivity} \times 0.16 + 0.10 \quad (\text{double } \texttt{0x4D03B0}, \texttt{0x4D03A8})$$
     Dengan slider `mouse_sensitivity ∈ [0.0, 1.0]` (step `0.1`, default `0.5`):
     - Min (`0.0`) → `0.10`
     - Default (`0.5`) → **`0.18`**
     - Max (`1.0`) → `0.26`
   - *(Catatan: Pada mode mouse, magnitudo delta piksel di-normalize arahnya di `Board_GetInputForce3D`, namun pada rasa kontrol modern/Android kita perlu opsi proporsional deadzone kecil agar gerakan mikro tidak memberi gaya penuh `0.18` saat kursor/jari hampir diam!)*

### 3.2 Desain Abstraksi `InputMapper` (C++20 + SDL3, Desktop & Android)

Agar fisika benar-benar agnostik terhadap perangkat input dan siap untuk **Android ARM64 (touch trackpad + Bluetooth gamepad)** serta **Desktop (mouse + keyboard WASD/Arrows + gamepad)**:

```cpp
enum class InputSourceKind : uint8_t {
    None,
    Keyboard,
    Mouse,
    Gamepad,
    TouchTrackpad,
};

struct InputState2D {
    float move_x = 0.0f;           // [-1.0, +1.0] (+X = kanan layar)
    float move_y = 0.0f;           // [-1.0, +1.0] (-Y = atas/maju layar, +Y = bawah/mundur)
    float analog_strength = 0.0f;  // [0.0, 1.0] skala proporsional untuk stick/touch/mouse
    InputSourceKind source = InputSourceKind::None;
    bool pause_pressed = false;
    bool respawn_pressed = false;  // opsional debug/quick-restart
};

struct InputConfig {
    float keyboard_force_scale = 0.12f;   // 0x4D03B8
    float mouse_sensitivity = 0.5f;       // [0.0, 1.0] -> force_scale = sens * 0.16 + 0.10
    float mouse_deadzone_px = 1.5f;       // hindari jitter mikro pada SDL relative mode
    float mouse_full_scale_px = 24.0f;    // delta piksel untuk mencapai 100% analog_strength
    float gamepad_deadzone = 0.15f;       // radial deadzone SDL_GAMEPAD_AXIS_LEFTX/Y
    float touch_full_scale_norm = 0.08f;  // 8% dimensi terpendek layar = 100% thrust trackpad
    bool  touch_relative_trackpad = true; // default Android: trackpad bebas di mana saja di layar
};
```

**Strategi Pemetaan Per-Perangkat di `InputMapper`:**
1. **Desktop Keyboard (SDL3 Scancodes):** Mendukung **Arrow keys** (default asli) sekaligus **WASD** (standar modern). Menormalisasi diagonal `(±1, ±1)` ke lingkaran satuan (`1 / √2`) agar gerak diagonal tidak lebih cepat 41%, dengan `force_scale = 0.12f`.
2. **Desktop Mouse (SDL3 Relative Mouse Mode):** Menggunakan `SDL_EVENT_MOUSE_MOTION` (`xrel, yrel`) yang diakumulasikan selama satu tick fisika 100 Hz (pengganti `GetCursorPos`/`SetCursorPos` yang bermasalah di Wayland/HiDPI/Android). Jika `hypot(dx, dy) > mouse_deadzone_px`, hitung arah ternormalisasi dan `analog_strength = clamp(mag / mouse_full_scale_px, 0..1)` (atau mode *classic binary-direction* untuk paritas 100% dengan `Board_GetInputForce3D`).
3. **Android Touch Trackpad (SDL3 `SDL_EVENT_FINGER_DOWN/MOTION/UP`):**
   - **Mode Trackpad Relatif (Recommended Default):** Jari menyentuh di mana saja di layar mengunci *anchor* (atau mengikuti delta geseran seperti bola trackball / mouse Hamsterball asli). Geseran jari `(dx, dy)` dinormalisasi terhadap `min(viewport_w, viewport_h) * touch_full_scale_norm`, memakai kurva respons identik dengan mode Mouse (`sens * 0.16 + 0.10`). Sangat natural untuk Hamsterball karena kontrol orisinalnya memang dirancang untuk mouse!
   - **Mode Virtual Joystick (Alternatif):** Anchor tetap pada titik `FINGER_DOWN`, vektor `finger_pos - anchor` di-clamp ke radius virtual pad.
4. **Gamepad (SDL3 `SDL_Gamepad` — Desktop & Android Bluetooth):** Membaca `LEFTX/LEFTY` (`[-32768, 32767]` → `[-1, 1]`), menerapkan *scaled radial deadzone* (`0.15`), fallback ke D-Pad, memakai `force_scale = 0.12f` (atau opsi sensitivitas analog).
5. **Konversi 2D → 3D Berbasis Kamera & Bidang Gravitasi:**
   - Dari kamera aktif, ambil vektor `cam_right` dan `cam_forward`, proyeksikan keduanya ke bidang gerak yang tegak lurus `gravity_up` (normalisasi setelah mengurangi komponen sepanjang `gravity_up`):
     $$\mathbf{f}_{\text{world}} = \text{normalize}(\text{move\_x} \cdot \mathbf{right}_{\perp} - \text{move\_y} \cdot \mathbf{forward}_{\perp}) \cdot \text{analog\_strength} \cdot \text{force\_scale}$$
   - Berfungsi mulus pada ketiga `gravity_plane` (`0`: XZ, `1`: YZ pada Up Race, `2`: XY pada Odd Race) maupun kamera berputar (`<CAM>` / `CameraLocus`).

---

## 4. Logika `FollowCamera` & Spline `CameraLocus`

### 4.1 Arsitektur Kamera Isometrik (`Scene_SetCamera` `0x00419FA0`)

Hamsterball **tidak** menggunakan chase-cam di belakang bola, melainkan **kamera isometrik tinggi** dengan sudut elevasi tetap (~42° dari horizontal) yang mengorbit di sekitar titik target.

**Parameter Inti Kamera:**

| Parameter | Offset `Scene` / Sumber | Nilai Default | Makna |
|-----------|-------------------------|---------------|-------|
| `orbit_angle` | `Scene+0x29BC` / `<CAM>` `RaceData.xml` | Per-level (radian) | Sudut azimut kamera di sekitar sumbu Y |
| `orbit_dist` | `Scene+0x29C0` | `800.0f` (Arena) / ~`450–800` | Jarak mata kamera dari target |
| `tilt_y` | konstanta `Scene_SetCamera` | **`0.9f`** | Komponen Y arah orbit → elevasi $\arctan(0.9) \approx 42^\circ$ |
| `cam_follow_factor` | `Ball+0x764` (`param_1[0x1D9]`) | `1.0f` (grounded) | Faktor lerp `display_pos` menuju `ball.pos` |
| `path_damping` | `Scene_SetCamera` | **`0.95f`** | Damping offset spline `CameraLocus` |
| `path_max_offset` | `0x004CFF78` | **`700.0f`** | Batas maksimum offset kamera dari bola saat memakai `CameraLocus` |
| `fov_y` / clip | `SPEC_M1.md` | `45°` (atau `60°` D3D), `near=10`, `far=10000` | Proyeksi perspektif |

### 4.2 Rumus Posisi Mata & Target (5 Mode `Scene_SetCamera`)

1. **Smooth Target (`ball.display_pos`, `Ball+0x758..0x760`):**
   Berbeda dari asumsi umum, efek *smooth follow* bukan berasal dari `Scene+0x3F1C`, melainkan dari interpolasi `display_pos` di akhir `Ball_Update`:
   ```cpp
   display_pos += (ball.pos - display_pos) * cam_follow_factor;
   if (!ball.on_ground) {
       cam_follow_factor *= 0.85f;                      // _DAT_004CF4C0: melambat lembut saat jatuh
   } else {
       cam_follow_factor = std::max(cam_follow_factor, 0.01f);
       cam_follow_factor = std::min(1.0f, cam_follow_factor * 1.05f); // _DAT_004CF4B8: cepat kembali ke 1.0
   }
   if (ball.cam_snap_flag) { // +0x769: spawn / respawn / teleport
       display_pos = ball.pos;
       ball.cam_snap_flag = false;
   }
   ```
2. **Mode 1 — Default Follow (tanpa `CameraLocus`):**
   `target = ball.display_pos + scene.cam_offset`.
3. **Mode 2 — Path Rail (`CameraLocus` Spline, `Scene+0x3F1C != NULL`):**
   - Jika `.MESHWORLD` memuat objek spline `CameraLocus` (Section 5 / Section 3):
     - Evaluasi posisi spline via **`Spline_EvalCubic` (`0x00467B40`)** dan **`Path_GetPosition` (`0x00467BF0`)**:
       $$f(u) = a_k u^3 + b_k u^2 + c_k u + d_k, \quad k = \lfloor t \rfloor, \; u = t - k$$
       Menghasilkan `(x(t), 0.0f, z(t))` (spline 2D pada bidang XZ).
     - Kemajuan parameter `t` dicari oleh **`Gear_AdvanceAlongPath` (`0x00418930`)** menggunakan *8-sample gradient descent* di sekitar `t` (`±step`, `±med`, `±far`):
       - Frame pertama: inisialisasi global (step `0.01`, hingga konvergen).
       - Per-tick reguler: 1 iterasi halus (step `0.001`) meminimalkan jarak ke `ball.display_pos`.
     - Posisi spline di-blend dengan posisi bola memakai `Wave_Sin` spring damping (`0.95f`), dengan offset terhadap bola di-clamp pada maksimum **`700.0f`** unit (`0x004CFF78`).
4. **Mode 3 — Camera Shake:** Menambahkan jitter acak `±50.0f` unit yang meluruh saat benturan keras / *mace* / *hammer*.
5. **Mode 4 — Camera Snap (`Scene+0x3F2C`):** Mengunci target seketika ke bola saat spawn/respawn tanpa lerp.
6. **Mode 5 — Orbital Eye Placement (dijalankan setiap frame):**
   ```cpp
   vec3 orbit_dir = normalize(vec3(cosf(orbit_angle), 0.9f, sinf(orbit_angle)));
   vec3 eye = target + orbit_dir * orbit_dist;
   // Up vector = (0, 1, 0) (D3D8 left-handed / dikonversi ke OpenGL ES right-handed di renderer)
   ```
   > **Catatan Sign Pitfall (`A3-CAMERA-PITFALLS.md`):** Pastikan konvensi tanda sumbu Z antara D3D8 left-handed dan OpenGL ES right-handed konsisten di seluruh `ViewMatrix` (lihat `SPEC_M1.md`). Di `CameraLookAt` (`0x00413280`) untuk Arena/Rumble, kamera mengarah ke marker `CAMERALOOKAT` dengan `orbit_angle = 45°`, `orbit_dist = 800.0f`, dan tetap diam di atas arena (tidak mengikuti bola).

### 4.3 Tabel Sudut `<CAM>` Asli (`originals/installed/extracted/RaceData.xml`)

Nilai `<CAM>` di `RaceData.xml` adalah sudut orbit awal (dalam radian) yang dibaca per-level:

| Race | `<CAM>` (rad) | Race | `<CAM>` (rad) | Race | `<CAM>` (rad) |
|------|---------------|------|---------------|------|---------------|
| Beginner Race (`Level1`) | `2.57` | Up Race | `0.33` | Wobbly Race | `0.00` |
| Cascade Race (`Level2`) | `0.64` | Neon Race | `0.00` | Glass Race | `0.71` |
| Intermediate Race (`Level3`) | `0.00` | Expert Race | `0.00` | Sky Race | `0.44` |
| Dizzy Race | `0.88` | Odd Race (`Level6`) | `1.28` | Master Race | `0.00` |
| Tower Race | `0.03` | Toob Race | `0.13` | Impossible Race | `0.50` |

---

## 5. Transformasi Visual `Sphere.MESH` & `Hamster-*.MESH`

### 5.1 Ukuran & Bounding Cube Aset `.MESH` Asli (Terverifikasi dari Biner)

Hasil inspeksi *trailing 24-byte `Cube`* pada file asli di `originals/installed/extracted/Meshes/`:

| File `.MESH` | Bounding Cube `(min) .. (max)` | Pusat / Catatan Geometri |
|--------------|--------------------------------|--------------------------|
| `Sphere.MESH` | `(-24, -24, -25) .. (+25, +24, +24)` | Bola kaca berpusat di `(0, 0, 0)`, jari-jari native ≈ `25..27` |
| `RBGlare.MESH` | `(-24, -24, -24) .. (+24, +24, -1)` | Hemisfer kilau kaca depan (`Z <= -1`, menghadap kamera) |
| `Sphere+Tar.MESH` | `(-4, -4, -25) .. (+23, +20, -2)` | Gumpalan tar yang menempel dan ikut berputar bersama bola |
| `SphereBreak1.MESH` / `2` | `(-25,-8,-24)..(25,25,24)` / `(-24,-24,-25)..(25,5,24)` | Belahan atas & bawah untuk animasi pecah (*shatter*) |
| `Hamster-Waiting.MESH` | `(-9, -28, -12) .. (+10, +4, +11)` | Berdiri diam; kaki sudah di `Y = -28` (dasar dalam bola!) |
| `Hamster-Trot1..3.MESH` | `(-10, -21, -20) .. (+10, -3, +20)` | Pose berlari horizontal sepanjang sumbu **±Z**, kaki di `Y = -21..-22` |
| `Dizzy.MESH` | `(-44, 0, -45) .. (+45, 0, +44)` | Cincin halo bintang pada bidang XZ (`Y = 0`) |
| `8Ball.MESH` | `(-25, -24, -25) .. (+24, +24, +25)` | Bola 8 musuh (dirender pada skala `35 / 27 ≈ 1.296`) |

> **Peringatan Case-Sensitivity (Linux & Android):** Kode biner asli memuat `"Meshes\\Hamster-trot1"` (huruf kecil `t`), sedangkan nama file di disk adalah `Hamster-Trot1.MESH` (huruf besar `T`). Asset resolver di `port/` wajib mendukung pencarian path **case-insensitive** pada sistem berkas POSIX.

### 5.2 Transformasi Rolling `Sphere.MESH`

Dari `Ball_Render` (`0x00402DE0`) dan `Ball_Update` (`0x00405E00` L903–916):
- **Skala Uniform:** `s = ball.radius * (1.0f / 27.0f)` (`_DAT_004CF39C ≈ 0.037037f`):
  - Normal (`r = 26.0`): `s = 0.963`
  - Shrunk (`r = 13.0`): `s = 0.481`
  - 8-Ball (`r = 35.0`): `s = 1.296`
- **Rotasi Menggelinding (No-Slip Rolling Quaternion):**
  Di biner asli, orientasi bola disimpan dalam matriks transformasi `4×4` pada `ball+0x1C..0x5C` yang diperbarui tiap tick berdasarkan perpindahan linear `Δp = new_pos - prev_pos`. Di port C++20, kita simpan orientasi bola sebagai **unit quaternion `q_roll`** agar bebas gimbal lock dan drift ortonormalitas:
  ```cpp
  vec3 up = -cm.gravity_dir;                       // (0, +1, 0) untuk plane 0
  vec3 dp_tan = dp - up * dot(dp, up);             // komponen perpindahan sejajar permukaan
  float dist = length(dp_tan);
  if (dist > 1e-5f) {
      vec3 roll_axis = normalize(cross(up, dp_tan));
      float dtheta = dist / ball.radius;           // Δθ = Δs / R (radian)
      quat q_delta = quat_from_axis_angle(roll_axis, dtheta);
      q_roll = normalize(q_delta * q_roll);        // pre-multiply di world space
  }
  mat4 M_sphere = translate(ball.pos) * mat4_from_quat(q_roll) * scale(ball.radius / 27.0f);
  ```
  *(Catatan tanda tangan: pada sistem koordinat left-handed vs right-handed, arah `cross(up, dp_tan)` vs `cross(dp_tan, up)` wajib diuji secara visual agar bagian atas bola bergulir ke arah gerak — bukan mundur!)*
- **`Sphere+Tar.MESH`:** Memakai matriks `M_sphere` yang persis sama ketika `tar_flag != 0`.
- **`RBGlare.MESH`:** Menggunakan posisi & skala yang sama, tetapi rotasinya selalu menghadap kamera (*billboard/view-aligned*), tidak ikut `q_roll`.

### 5.3 Transformasi & Animasi Hamster Internal (`Hamster-Waiting` / `Hamster-Trot1..3`)

Berbeda dari cangkang kaca, hamster **TIDAK ikut berputar bersama `q_roll`** — ia tetap berdiri tegak di bagian bawah bola sambil menghadap arah lari:

1. **Posisi & Skala:** Ditempatkan tepat di pusat bola `ball.pos` dengan skala `ball.radius / 27.0f` (karena vertex mesh hamster sudah memiliki offset kaki di `Y = -21..-28`).
2. **Orientasi Bidang Gravitasi & Smooth Yaw (`Ball_Update` L936–968):**
   - Arah hadap saat ini disimpan sebagai vektor 2D `facing = (-sin(yaw), cos(yaw))` (`ball+0x190/+0x194`).
   - Target sudut `target_yaw` (`ball+0x198`) dihitung dari `Ball_ApplyForceV2` (saat input aktif) atau dari perpindahan aktual `dp` (sesuai `gravity_plane`: `atan2(dx, dz)` untuk plane 0, `atan2(-dy, dz)` untuk plane 1, `atan2(dx, dy)` untuk plane 2).
   - Tiap tick, `yaw` berputar halus menuju `target_yaw` (dalam `3` langkah sudut kecil saat meluncur bebas, atau `15` langkah cepat saat pemain aktif memberi gaya `ball+0x19C == 1`).
3. **Frame-Swap Animasi Trot (`Ball_Update` L455–474):**
   ```cpp
   float disp = length(dp);
   float inc = disp * 0.2f;                         // _DAT_004CF374
   if (inc < kIdleThreshold) {
       // Diam / sangat lambat -> tampilkan Hamster-Waiting.MESH
       hamster_mesh = HamsterWaiting;
   } else {
       inc = std::min(inc, 0.2f);                   // cap kecepatan animasi
       anim_phase += inc;                           // ball+0x150
       if (anim_phase >= 3.0f) anim_phase -= 3.0f;  // wrap siklus 3 frame
       int frame = static_cast<int>(anim_phase) % 3; // 0 -> Trot1, 1 -> Trot2, 2 -> Trot3
   }
   ```
4. **Centrifuge / Tumble Pitch (`Ball_Update` L972–1041):**
   - Menjalankan 3 sub-iterasi per tick membandingkan kecepatan bola dengan `ball.max_speed * threshold`.
   - Saat kecepatan rendah/normal: hamster sedikit mencondongkan badan ke depan lalu kembali ke `0°` (`hamster_pitch = 0`).
   - Saat kecepatan sangat tinggi (*centrifuge*): hamster terlempar naik menyusuri dinding dalam bola dan berputar penuh (`pitch` berakumulasi 360°), memberi efek khas Hamsterball saat ngebut di turunan curam!
5. **Matriks Akhir Hamster:**
   ```cpp
   mat4 M_hamster = translate(ball.pos)
                  * align_up_to_gravity(up)
                  * rotate_y(hamster_yaw)
                  * rotate_x(hamster_pitch)
                  * scale(ball.radius / 27.0f);
   ```
6. **Efek Status & Shadow (`Ball_RenderAI` `0x00403DC0`, `Ball_RenderShadow` `0x00401920`):**
   - **Fade-In Stun:** Alpha blending pada `Sphere.MESH` & `Hamster-*.MESH` memakai `ball.alpha` (`+0x2FC`, `0.0 → 1.0`).
   - **Bintang Pusing (`show_stars == 1`):** 8 sprite `star.png` (interval 45°) berputar melingkar dengan radius yang mengecil (*converging spiral*) seiring `stun_timer` turun `150 → 0`, ditambah halo `Dizzy.MESH` saat dizzy aktif.
   - **Sweat Bubbles (`sweat_flag == 1 && toggle_timer.active`):** Sprite `sweat.png` berkedip setiap `20` tick di `(pos.x, pos.y + radius * 0.0385f * 65.0f, pos.z)` dengan skala `radius * 0.0385f`.
   - **Shadow Decal:** Diproyeksikan via raycast tepat di atas lantai di bawah bola (`hit_y + depth_bias`) dengan skala `ball.radius / 35.0f` (`_DAT_004CF398`).

---

## 6. Struktur Modul & Rencana Pengujian Headless M2

Setelah spesifikasi ini disetujui, implementasi M2 akan dibangun **headless-first** (terkompilasi dan diuji dengan ASan/UBSan + CTest di Linux sebelum disambungkan ke renderer OpenGL ES 3.0 & Android NDK):

| Modul | File Target | Tanggung Jawab |
|-------|-------------|----------------|
| Math | `port/src/math/MathTypes.hpp` | `Vec2`, `Vec3`, `Mat4`, `Quat`, `AABB` (pure C++20, zero dependency) |
| Collision | `port/src/physics/CollisionWorld.{hpp,cpp}` | Pembangun `SpatialTree` dari `MeshWorld`, `SweepSphere`, `Raycast`, tag `N:`/`E:` |
| Ball Physics | `port/src/physics/BallPhysics.{hpp,cpp}` | Fixed-step 100 Hz `BallState`, 2-velocity integration, gravity planes, sweat mode, dizzy/shatter/LGP respawn, visual rolling quat + hamster yaw/trot/pitch |
| Input | `port/src/input/InputMapper.{hpp,cpp}` | Abstraksi `InputMapper` (Keyboard/Mouse/Gamepad/Touch Trackpad + proyeksi kamera-ke-dunia) |
| Camera | `port/src/camera/FollowCamera.{hpp,cpp}` | 5 mode kamera isometrik, `display_pos` smoothing, `CameraLocus` cubic spline + gradient descent, `<CAM>` loader |
| Tests | `port/tests/test_physics_m2.cpp` | Unit test deterministik: drop test & bounce di `Level1.MESHWORLD`, slope climbing (30° speed vs 60° sweat), raycast spawn-Y `Level3.MESHWORLD`, dizzy/LGP respawn, `CameraLocus` spline, & rolling quaternion |

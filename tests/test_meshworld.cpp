#include "core/BinaryReader.hpp"
#include "core/MeshWorldLoader.hpp"
#include "core/ObjExporter.hpp"

#include <bit>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

using namespace hb::core;

int g_failures = 0;

#define EXPECT_TRUE(cond)                                                              \
    do {                                                                               \
        if (!(cond)) {                                                                 \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__                      \
                      << " EXPECT_TRUE(" #cond ") failed\n";                           \
            ++g_failures;                                                              \
            return;                                                                    \
        }                                                                              \
    } while (0)

#define EXPECT_EQ(a, b)                                                                \
    do {                                                                               \
        if (!((a) == (b))) {                                                           \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__                      \
                      << " EXPECT_EQ(" #a ", " #b ") failed\n";                        \
            ++g_failures;                                                              \
            return;                                                                    \
        }                                                                              \
    } while (0)

#define EXPECT_NEAR(a, b, eps)                                                         \
    do {                                                                               \
        if (std::fabs((a) - (b)) > (eps)) {                                            \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__                      \
                      << " EXPECT_NEAR(" #a ", " #b ") failed: got " << (a)            \
                      << " expected " << (b) << "\n";                                  \
            ++g_failures;                                                              \
            return;                                                                    \
        }                                                                              \
    } while (0)

/**
 * Little-endian binary serializer used to generate synthetic .MESHWORLD buffers
 * strictly conforming to port/docs/SPEC_M1.md (independent of host struct layout).
 */
class SyntheticWriter {
public:
    void write_u32(uint32_t v) {
        buf_.push_back(static_cast<uint8_t>(v & 0xFFU));
        buf_.push_back(static_cast<uint8_t>((v >> 8U) & 0xFFU));
        buf_.push_back(static_cast<uint8_t>((v >> 16U) & 0xFFU));
        buf_.push_back(static_cast<uint8_t>((v >> 24U) & 0xFFU));
    }

    void write_i32(int32_t v) { write_u32(std::bit_cast<uint32_t>(v)); }

    void write_f32(float v) { write_u32(std::bit_cast<uint32_t>(v)); }

    void write_vec3(float x, float y, float z) {
        write_f32(x);
        write_f32(y);
        write_f32(z);
    }

    void write_rgba(float r, float g, float b, float a) {
        write_f32(r);
        write_f32(g);
        write_f32(b);
        write_f32(a);
    }

    void write_string(const std::string& s) {
        write_i32(static_cast<int32_t>(s.size() + 1U));
        for (char c : s) {
            buf_.push_back(static_cast<uint8_t>(c));
        }
        buf_.push_back(0x00U);
    }

    void write_material(float dr, float dg, float db, float da,
                        const std::string& tex = "",
                        int32_t has_refl = 0) {
        write_rgba(dr * 0.7f, dg * 0.7f, db * 0.7f, da);  // ambient
        write_rgba(dr, dg, db, da);                       // diffuse
        write_rgba(0.1f, 0.1f, 0.1f, 1.0f);               // specular
        write_rgba(0.0f, 0.0f, 0.0f, 1.0f);               // emissive
        write_f32(16.0f);                                 // power
        write_i32(has_refl);                              // has_reflection
        if (tex.empty()) {
            write_i32(0);                                 // has_texture = 0
        } else {
            write_i32(1);                                 // has_texture = 1
            write_string(tex);
        }
    }

    void write_vertex(float x, float y, float z,
                      float nx, float ny, float nz,
                      float u, float v) {
        write_vec3(x, y, z);
        write_vec3(nx, ny, nz);
        write_f32(u);
        write_f32(v);
    }

    [[nodiscard]] const std::vector<uint8_t>& bytes() const { return buf_; }

private:
    std::vector<uint8_t> buf_;
};

std::vector<uint8_t> build_synthetic_full_meshworld() {
    SyntheticWriter w;

    // Section 1: Ref Points (3 entities)
    w.write_i32(3);
    // 1. START1-1 (no material)
    w.write_string("START1-1");
    w.write_vec3(10.0f, 26.0f, 0.0f);
    w.write_vec3(0.0f, 90.0f, 0.0f);
    w.write_i32(0);
    // 2. FLAG02 (with material + texture)
    w.write_string("FLAG02");
    w.write_vec3(200.0f, 30.0f, 150.0f);
    w.write_vec3(0.0f, 0.0f, 0.0f);
    w.write_i32(1);
    w.write_material(1.0f, 1.0f, 1.0f, 1.0f, "BlackCheckerFlag.png", 0);
    // 3. CAMERALOOKAT
    w.write_string("CAMERALOOKAT");
    w.write_vec3(100.0f, 50.0f, 75.0f);
    w.write_vec3(0.0f, 0.0f, 0.0f);
    w.write_i32(0);

    // Section 2: Splines (1 CameraLocus spline with 4 points)
    w.write_i32(1);
    w.write_string("CameraLocus");
    w.write_i32(4);
    w.write_vec3(0.0f, 100.0f, -100.0f);
    w.write_vec3(100.0f, 100.0f, 0.0f);
    w.write_vec3(200.0f, 100.0f, 100.0f);
    w.write_vec3(300.0f, 100.0f, 200.0f);

    // Section 3: Lights (1 DISTANTLIGHT)
    w.write_i32(1);
    w.write_i32(0);  // DISTANTLIGHT
    w.write_vec3(500.0f, 800.0f, -300.0f);
    w.write_vec3(0.0f, 0.0f, 0.0f);
    w.write_vec3(1.0f, 0.95f, 0.90f);

    // Section 4: Background & Ambient RGB
    w.write_vec3(1.0f, 0.75f, 0.50f);
    w.write_vec3(0.45f, 0.45f, 0.45f);

    // Section 5: Global Vertex Buffer (8 vertices)
    // Vertices 0..4 form a 3-triangle strip on Y=0 floor (normal +Y).
    // Vertices 5..7 form a single triangle for decal/trigger geoms.
    w.write_i32(8);
    w.write_vertex(0.0f,   0.0f, 0.0f,  0.0f, 1.0f, 0.0f, 0.0f, 0.0f);
    w.write_vertex(0.0f,   0.0f, 50.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f);
    w.write_vertex(50.0f,  0.0f, 0.0f,  0.0f, 1.0f, 0.0f, 1.0f, 0.0f);
    w.write_vertex(50.0f,  0.0f, 50.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f);
    w.write_vertex(100.0f, 0.0f, 0.0f,  0.0f, 1.0f, 0.0f, 2.0f, 0.0f);

    w.write_vertex(10.0f, 1.0f, 10.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.25f);
    w.write_vertex(10.0f, 1.0f, 40.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.75f);
    w.write_vertex(40.0f, 1.0f, 10.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.25f);

    // Section 6: Subdivided Octree (root -> 2 child leaves)
    w.write_vec3(0.0f, 0.0f, 0.0f);
    w.write_vec3(100.0f, 1.0f, 50.0f);
    w.write_i32(2);  // 2 child nodes

    // Child leaf 0: 4 geoms (opaque unnamed, S:WALLS(NOSHADOW), O:TOOB, T:StartSpot(NOCOLLIDE))
    w.write_vec3(0.0f, 0.0f, 0.0f);
    w.write_vec3(50.0f, 1.0f, 50.0f);
    w.write_i32(0);  // leaf
    w.write_i32(4);  // geom_count

    // Geom 0: unnamed opaque floor with 3-triangle strip
    w.write_string("");
    w.write_material(1.0f, 1.0f, 1.0f, 1.0f, "OrangeChecker.bmp");
    w.write_i32(1);
    w.write_i32(3);  // 3 triangles -> vertices [0..4]
    w.write_i32(0);

    // Geom 1: S:WALLS(NOSHADOW)
    w.write_string("S:WALLS(NOSHADOW)");
    w.write_material(1.0f, 0.5f, 0.0f, 1.0f, "");
    w.write_i32(1);
    w.write_i32(1);
    w.write_i32(5);

    // Geom 2: O:TOOB (translucent)
    w.write_string("O:TOOB");
    w.write_material(0.8f, 0.9f, 1.0f, 0.5f, "OrangeChecker.bmp", 1);
    w.write_i32(1);
    w.write_i32(1);
    w.write_i32(5);

    // Geom 3: T:StartSpot(NOCOLLIDE) (decal)
    w.write_string("T:StartSpot(NOCOLLIDE)");
    w.write_material(1.0f, 1.0f, 1.0f, 1.0f, "Decal-Start.png");
    w.write_i32(1);
    w.write_i32(1);
    w.write_i32(5);

    // Child leaf 1: 3 geoms (N:GOAL, N:GLASS, E:LIMIT)
    w.write_vec3(50.0f, 0.0f, 0.0f);
    w.write_vec3(100.0f, 1.0f, 50.0f);
    w.write_i32(0);  // leaf
    w.write_i32(3);  // geom_count

    // Geom 4: N:GOAL
    w.write_string("N:GOAL");
    w.write_material(1.0f, 1.0f, 1.0f, 1.0f, "goal.png");
    w.write_i32(1);
    w.write_i32(1);
    w.write_i32(5);

    // Geom 5: N:GLASS
    w.write_string("N:GLASS");
    w.write_material(0.7f, 0.9f, 1.0f, 0.6f, "");
    w.write_i32(1);
    w.write_i32(1);
    w.write_i32(5);

    // Geom 6: E:LIMIT (invisible trigger)
    w.write_string("E:LIMIT");
    w.write_material(0.5f, 0.5f, 0.5f, 0.5f, "");
    w.write_i32(1);
    w.write_i32(2);  // 2 triangles -> vertices [0..3]
    w.write_i32(0);

    return w.bytes();
}

void test_binary_reader_scalars_and_bounds() {
    const std::vector<uint8_t> data = {
        0xFE,                                      // u8=254, i8=-2
        0x34, 0x12,                                // u16=0x1234
        0x78, 0x56, 0x34, 0x12,                    // u32=0x12345678
        0xFF, 0xFF, 0xFF, 0xFF,                    // i32=-1
        0x00, 0x00, 0xC0, 0xBF,                    // f32=-1.5f
        0x01, 0x00, 0x00, 0x00, 0x00,              // empty length-prefixed string ""
        0x06, 0x00, 0x00, 0x00, 'H', 'e', 'l', 'l', 'o', 0x00  // "Hello"
    };

    BinaryReader r(data);
    uint8_t u8 = 0;
    uint16_t u16 = 0;
    uint32_t u32 = 0;
    int32_t i32 = 0;
    float f32 = 0.0f;
    std::string s_empty;
    std::string s_hello;

    EXPECT_TRUE(r.read_u8(u8));
    EXPECT_EQ(u8, 0xFEU);
    EXPECT_TRUE(r.read_u16(u16));
    EXPECT_EQ(u16, 0x1234U);
    EXPECT_TRUE(r.read_u32(u32));
    EXPECT_EQ(u32, 0x12345678U);
    EXPECT_TRUE(r.read_i32(i32));
    EXPECT_EQ(i32, -1);
    EXPECT_TRUE(r.read_f32(f32));
    EXPECT_NEAR(f32, -1.5f, 1e-6f);
    EXPECT_TRUE(r.read_length_prefixed_string(s_empty));
    EXPECT_EQ(s_empty, "");
    EXPECT_TRUE(r.read_length_prefixed_string(s_hello));
    EXPECT_EQ(s_hello, "Hello");
    EXPECT_TRUE(r.eof());

    // Any further read must fail cleanly without OOB.
    EXPECT_TRUE(!r.read_u8(u8));
    EXPECT_TRUE(r.has_error());

    // Overflow-safe skip check (SIZE_MAX must never wrap around).
    BinaryReader r2(data);
    EXPECT_TRUE(!r2.skip(std::numeric_limits<size_t>::max()));
    EXPECT_TRUE(r2.has_error());

    // Malicious huge string length.
    const std::vector<uint8_t> bad_str = {0xFF, 0xFF, 0xFF, 0x7F, 'A', 0x00};
    BinaryReader r3(bad_str);
    std::string tmp;
    EXPECT_TRUE(!r3.read_length_prefixed_string(tmp));
    EXPECT_TRUE(r3.has_error());

    std::cout << "[PASS] test_binary_reader_scalars_and_bounds\n";
}

void test_synthetic_full_meshworld() {
    const std::vector<uint8_t> raw = build_synthetic_full_meshworld();
    const MeshWorldLoadResult res = MeshWorldLoader::load_from_memory(raw);
    EXPECT_TRUE(res.ok);

    const MeshWorld& w = res.world;
    EXPECT_EQ(w.source_byte_size, raw.size());
    EXPECT_EQ(w.ref_points.size(), 3U);
    EXPECT_EQ(w.ref_points[0].name, "START1-1");
    EXPECT_NEAR(w.ref_points[0].position.y, 26.0f, 1e-5f);
    EXPECT_EQ(w.ref_points[1].name, "FLAG02");
    EXPECT_TRUE(w.ref_points[1].has_material);
    EXPECT_EQ(w.ref_points[1].material.texture_filename, "BlackCheckerFlag.png");
    EXPECT_EQ(w.ref_points[2].name, "CAMERALOOKAT");

    EXPECT_EQ(w.splines.size(), 1U);
    EXPECT_EQ(w.splines[0].name, "CameraLocus");
    EXPECT_EQ(w.splines[0].points.size(), 4U);

    EXPECT_EQ(w.lights.size(), 1U);
    EXPECT_EQ(w.lights[0].type, 0);
    EXPECT_NEAR(w.lights[0].color.g, 0.95f, 1e-5f);

    EXPECT_NEAR(w.background_color.r, 1.0f, 1e-5f);
    EXPECT_NEAR(w.ambient_color.b, 0.45f, 1e-5f);

    EXPECT_EQ(w.vertices.size(), 8U);
    EXPECT_EQ(w.octree_node_count, 3U);
    EXPECT_EQ(w.octree_leaf_count, 2U);
    EXPECT_EQ(w.geoms.size(), 7U);
    EXPECT_EQ(w.total_strip_count, 7ULL);
    EXPECT_EQ(w.total_triangle_count, 10ULL);      // 3+1+1+1+1+1+2
    EXPECT_EQ(w.renderable_triangle_count, 8ULL);  // excludes E:LIMIT (2 tris)

    // Verify alternating triangle strip expansion on Geom 0 (3 tris starting at 0):
    //   t=0 (even): (0, 1, 2)
    //   t=1 (odd) : (1, 3, 2)
    //   t=2 (even): (2, 3, 4)
    const std::vector<uint32_t> expected_indices = {0, 1, 2, 1, 3, 2, 2, 3, 4};
    EXPECT_EQ(w.geoms[0].indices, expected_indices);

    // Verify prefix classification flags
    EXPECT_TRUE(w.geoms[1].flags.no_shadow);
    EXPECT_TRUE(w.geoms[2].flags.is_translucent);
    EXPECT_TRUE(w.geoms[3].flags.is_decal && w.geoms[3].flags.no_collide);
    EXPECT_TRUE(w.geoms[4].flags.interactive && !w.geoms[4].flags.no_render);
    EXPECT_TRUE(w.geoms[5].flags.is_alpha_test && w.geoms[5].flags.interactive);
    EXPECT_TRUE(w.geoms[6].flags.no_render);

    // Verify unique sorted textures (from both RefPoints and Geoms)
    const std::vector<std::string> expected_tex = {
        "BlackCheckerFlag.png",
        "Decal-Start.png",
        "OrangeChecker.bmp",
        "goal.png",
    };
    EXPECT_EQ(w.unique_textures(), expected_tex);

    std::cout << "[PASS] test_synthetic_full_meshworld\n";
}

void test_obj_export_synthetic() {
    const std::vector<uint8_t> raw = build_synthetic_full_meshworld();
    const MeshWorldLoadResult res = MeshWorldLoader::load_from_memory(raw);
    EXPECT_TRUE(res.ok);

    namespace fs = std::filesystem;
    const fs::path tmp_obj = fs::temp_directory_path() / "hb_synthetic_test.obj";
    const fs::path tmp_mtl = fs::temp_directory_path() / "hb_synthetic_test.mtl";

    // Default export skips invisible E:LIMIT geom (6 geoms, 8 triangles).
    const ObjExportResult exp = ObjExporter::export_to_file(res.world, tmp_obj.string());
    EXPECT_TRUE(exp.ok);
    EXPECT_EQ(exp.exported_geoms, 6U);
    EXPECT_EQ(exp.exported_triangles, 8U);
    EXPECT_TRUE(fs::exists(tmp_obj));
    EXPECT_TRUE(fs::exists(tmp_mtl));

    // Verify OBJ contents (8 v, 8 vt, 8 vn, 8 faces, mtllib).
    std::ifstream in(tmp_obj);
    std::string line;
    size_t v_cnt = 0, vt_cnt = 0, vn_cnt = 0, f_cnt = 0;
    bool has_mtllib = false;
    while (std::getline(in, line)) {
        if (line.rfind("mtllib ", 0) == 0) has_mtllib = true;
        else if (line.rfind("v ", 0) == 0) ++v_cnt;
        else if (line.rfind("vt ", 0) == 0) ++vt_cnt;
        else if (line.rfind("vn ", 0) == 0) ++vn_cnt;
        else if (line.rfind("f ", 0) == 0) ++f_cnt;
    }
    EXPECT_TRUE(has_mtllib);
    EXPECT_EQ(v_cnt, 8U);
    EXPECT_EQ(vt_cnt, 8U);
    EXPECT_EQ(vn_cnt, 8U);
    EXPECT_EQ(f_cnt, 8U);

    // Export with include_triggers = true -> all 7 geoms, 10 triangles.
    ObjExportOptions opts_all;
    opts_all.include_triggers = true;
    const ObjExportResult exp_all =
        ObjExporter::export_to_file(res.world, tmp_obj.string(), opts_all);
    EXPECT_TRUE(exp_all.ok);
    EXPECT_EQ(exp_all.exported_geoms, 7U);
    EXPECT_EQ(exp_all.exported_triangles, 10U);

    std::error_code ec;
    fs::remove(tmp_obj, ec);
    fs::remove(tmp_mtl, ec);

    std::cout << "[PASS] test_obj_export_synthetic\n";
}

void test_corrupt_and_truncated_inputs() {
    const std::vector<uint8_t> valid = build_synthetic_full_meshworld();

    // 1. Every possible truncation length [0 .. valid.size()-1] must fail cleanly without OOB.
    for (size_t trunc = 0; trunc < valid.size(); ++trunc) {
        const auto res = MeshWorldLoader::load_from_memory(
            std::span<const uint8_t>(valid.data(), trunc));
        EXPECT_TRUE(!res.ok);
    }

    // 2. Trailing unread byte must fail exact-EOF check.
    std::vector<uint8_t> trailing = valid;
    trailing.push_back(0x42U);
    EXPECT_TRUE(!MeshWorldLoader::load_from_memory(trailing).ok);

    // 3. Out-of-bounds strip vertex reference must fail cleanly.
    {
        SyntheticWriter w;
        w.write_i32(0);  // ref points
        w.write_i32(0);  // splines
        w.write_i32(0);  // lights
        w.write_vec3(0.0f, 0.0f, 0.0f);
        w.write_vec3(0.0f, 0.0f, 0.0f);
        w.write_i32(3);  // only 3 vertices
        w.write_vertex(0, 0, 0, 0, 1, 0, 0, 0);
        w.write_vertex(0, 0, 1, 0, 1, 0, 0, 1);
        w.write_vertex(1, 0, 0, 0, 1, 0, 1, 0);
        w.write_vec3(0, 0, 0);
        w.write_vec3(1, 0, 1);
        w.write_i32(0);  // leaf
        w.write_i32(1);  // 1 geom
        w.write_string("BAD_STRIP");
        w.write_material(1, 1, 1, 1);
        w.write_i32(1);  // 1 strip
        w.write_i32(2);  // requires 4 vertices, but only 3 exist!
        w.write_i32(0);
        EXPECT_TRUE(!MeshWorldLoader::load_from_memory(w.bytes()).ok);
    }

    // 4. Unsupported light type (!= 0) must fail cleanly.
    {
        SyntheticWriter w;
        w.write_i32(0);
        w.write_i32(0);
        w.write_i32(1);   // 1 light
        w.write_i32(99);  // unsupported light_type
        EXPECT_TRUE(!MeshWorldLoader::load_from_memory(w.bytes()).ok);
    }

    // 5. Excessive octree recursion depth (> 64) must fail cleanly without stack overflow.
    {
        SyntheticWriter w;
        w.write_i32(0);
        w.write_i32(0);
        w.write_i32(0);
        w.write_vec3(0, 0, 0);
        w.write_vec3(0, 0, 0);
        w.write_i32(0);  // 0 vertices
        for (int depth = 0; depth < 70; ++depth) {
            w.write_vec3(0, 0, 0);
            w.write_vec3(1, 1, 1);
            w.write_i32(1);  // 1 child -> keeps recursing
        }
        EXPECT_TRUE(!MeshWorldLoader::load_from_memory(w.bytes()).ok);
    }

    std::cout << "[PASS] test_corrupt_and_truncated_inputs (" << valid.size()
              << " truncation offsets + 4 corruption cases)\n";
}

}  // namespace

int main() {
    test_binary_reader_scalars_and_bounds();
    test_synthetic_full_meshworld();
    test_obj_export_synthetic();
    test_corrupt_and_truncated_inputs();

    if (g_failures > 0) {
        std::cerr << "\n[SUMMARY] FAILED with " << g_failures << " failure(s).\n";
        return 1;
    }

    std::cout << "\n[SUMMARY] ALL UNIT TESTS PASSED.\n";
    return 0;
}

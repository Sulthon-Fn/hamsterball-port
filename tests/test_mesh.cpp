#include "core/MeshLoader.hpp"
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

/** Little-endian synthetic .MESH serializer conforming to port/docs/SPEC_MESH.md. */
class SyntheticMeshWriter {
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
                        const std::string& tex, int32_t has_refl) {
        write_rgba(dr * 0.6f, dg * 0.6f, db * 0.6f, da);
        write_rgba(dr, dg, db, da);
        write_rgba(0.2f, 0.2f, 0.2f, 1.0f);
        write_rgba(0.0f, 0.0f, 0.0f, 1.0f);
        write_f32(24.0f);
        write_i32(has_refl);
        if (tex.empty()) {
            write_i32(0);
        } else {
            write_i32(1);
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

std::vector<uint8_t> build_synthetic_mesh() {
    SyntheticMeshWriter w;

    // 2 sub-objects
    w.write_i32(2);

    // Sub-object 0: "Sphere01" (reflective + textured, 1 strip of 3 tris = 5 inline verts)
    w.write_string("Sphere01");
    w.write_vec3(1.0f, 2.0f, 3.0f);
    w.write_material(1.0f, 1.0f, 1.0f, 1.0f, "HamsterBall.png", 1);
    w.write_i32(1);  // strip_count
    w.write_i32(3);  // triangle_count -> 5 inline vertices
    w.write_vertex(-25.0f, 0.0f, -25.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f);
    w.write_vertex(-25.0f, 0.0f,  25.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f);
    w.write_vertex(  0.0f, 5.0f, -25.0f, 0.0f, 1.0f, 0.0f, 0.5f, 0.0f);
    w.write_vertex(  0.0f, 5.0f,  25.0f, 0.0f, 1.0f, 0.0f, 0.5f, 1.0f);
    w.write_vertex( 25.0f, 0.0f, -25.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f);

    // Sub-object 1: "Rim01" (untextured, 2 strips: 1 tri + 2 tris = 3 + 4 = 7 inline verts)
    w.write_string("Rim01");
    w.write_vec3(0.0f, 0.0f, 0.0f);
    w.write_material(0.9f, 0.2f, 0.1f, 0.8f, "", 0);
    w.write_i32(2);  // strip_count
    // Strip 0: 1 tri (3 verts)
    w.write_i32(1);
    w.write_vertex(-10.0f, 10.0f, 0.0f, 0.0f, 0.0f, -1.0f, 0.0f, 0.0f);
    w.write_vertex(  0.0f, 20.0f, 0.0f, 0.0f, 0.0f, -1.0f, 0.5f, 1.0f);
    w.write_vertex( 10.0f, 10.0f, 0.0f, 0.0f, 0.0f, -1.0f, 1.0f, 0.0f);
    // Strip 1: 2 tris (4 verts)
    w.write_i32(2);
    w.write_vertex(-10.0f, -10.0f, 0.0f, 0.0f, 0.0f, -1.0f, 0.0f, 0.0f);
    w.write_vertex(-10.0f,   0.0f, 0.0f, 0.0f, 0.0f, -1.0f, 0.0f, 1.0f);
    w.write_vertex( 10.0f, -10.0f, 0.0f, 0.0f, 0.0f, -1.0f, 1.0f, 0.0f);
    w.write_vertex( 10.0f,   0.0f, 0.0f, 0.0f, 0.0f, -1.0f, 1.0f, 1.0f);

    // Trailing 24-byte Cube bounding box
    w.write_vec3(-25.0f, -10.0f, -25.0f);
    w.write_vec3( 25.0f,  20.0f,  25.0f);

    return w.bytes();
}

void test_synthetic_mesh_parse() {
    const std::vector<uint8_t> raw = build_synthetic_mesh();
    const MeshLoadResult res = MeshLoader::load_from_memory(raw);
    EXPECT_TRUE(res.ok);

    const MeshModel& m = res.model;
    EXPECT_EQ(m.source_byte_size, raw.size());
    EXPECT_EQ(m.objects.size(), 2U);
    EXPECT_EQ(m.total_strip_count, 3ULL);
    EXPECT_EQ(m.total_vertex_count, 12ULL);   // 5 + (3 + 4)
    EXPECT_EQ(m.total_triangle_count, 6ULL);  // 3 + (1 + 2)

    // Sub-object 0 verification
    const MeshSubObject& s0 = m.objects[0];
    EXPECT_EQ(s0.name, "Sphere01");
    EXPECT_NEAR(s0.pivot.x, 1.0f, 1e-5f);
    EXPECT_NEAR(s0.pivot.y, 2.0f, 1e-5f);
    EXPECT_NEAR(s0.pivot.z, 3.0f, 1e-5f);
    EXPECT_TRUE(s0.material.has_reflection);
    EXPECT_TRUE(s0.material.has_texture);
    EXPECT_EQ(s0.material.texture_filename, "HamsterBall.png");
    EXPECT_EQ(s0.vertices.size(), 5U);
    EXPECT_EQ(s0.triangle_count, 3U);
    const std::vector<uint32_t> expected_s0_idx = {0, 1, 2, 1, 3, 2, 2, 3, 4};
    EXPECT_EQ(s0.indices, expected_s0_idx);

    // Sub-object 1 verification (multi-strip vertex base offset = 3 for strip 1)
    const MeshSubObject& s1 = m.objects[1];
    EXPECT_EQ(s1.name, "Rim01");
    EXPECT_TRUE(!s1.material.has_reflection);
    EXPECT_TRUE(!s1.material.has_texture);
    EXPECT_EQ(s1.vertices.size(), 7U);
    EXPECT_EQ(s1.triangle_count, 3U);
    const std::vector<uint32_t> expected_s1_idx = {0, 1, 2, 3, 4, 5, 4, 6, 5};
    EXPECT_EQ(s1.indices, expected_s1_idx);

    // File bounds vs computed bounds
    EXPECT_NEAR(m.file_bounds.min.x, -25.0f, 1e-5f);
    EXPECT_NEAR(m.file_bounds.max.y,  20.0f, 1e-5f);
    EXPECT_NEAR(m.computed_bounds.min.y, -10.0f, 1e-5f);
    EXPECT_NEAR(m.computed_bounds.max.z,  25.0f, 1e-5f);

    // Unique textures
    const std::vector<std::string> expected_tex = {"HamsterBall.png"};
    EXPECT_EQ(m.unique_textures(), expected_tex);

    std::cout << "[PASS] test_synthetic_mesh_parse\n";
}

void test_synthetic_mesh_obj_export() {
    const std::vector<uint8_t> raw = build_synthetic_mesh();
    const MeshLoadResult res = MeshLoader::load_from_memory(raw);
    EXPECT_TRUE(res.ok);

    namespace fs = std::filesystem;
    const fs::path tmp_obj = fs::temp_directory_path() / "hb_synthetic_model.obj";
    const fs::path tmp_mtl = fs::temp_directory_path() / "hb_synthetic_model.mtl";

    const ObjExportResult exp = ObjExporter::export_to_file(res.model, tmp_obj.string());
    EXPECT_TRUE(exp.ok);
    EXPECT_EQ(exp.exported_geoms, 2U);
    EXPECT_EQ(exp.exported_triangles, 6U);
    EXPECT_TRUE(fs::exists(tmp_obj));
    EXPECT_TRUE(fs::exists(tmp_mtl));

    std::ifstream in(tmp_obj);
    std::string line;
    size_t v_cnt = 0, vt_cnt = 0, vn_cnt = 0, f_cnt = 0, g_cnt = 0;
    while (std::getline(in, line)) {
        if (line.rfind("v ", 0) == 0) ++v_cnt;
        else if (line.rfind("vt ", 0) == 0) ++vt_cnt;
        else if (line.rfind("vn ", 0) == 0) ++vn_cnt;
        else if (line.rfind("f ", 0) == 0) ++f_cnt;
        else if (line.rfind("g ", 0) == 0) ++g_cnt;
    }
    EXPECT_EQ(v_cnt, 12U);
    EXPECT_EQ(vt_cnt, 12U);
    EXPECT_EQ(vn_cnt, 12U);
    EXPECT_EQ(f_cnt, 6U);
    EXPECT_EQ(g_cnt, 2U);

    std::error_code ec;
    fs::remove(tmp_obj, ec);
    fs::remove(tmp_mtl, ec);

    std::cout << "[PASS] test_synthetic_mesh_obj_export\n";
}

void test_mesh_truncation_and_corruption() {
    const std::vector<uint8_t> valid = build_synthetic_mesh();

    // Every truncation offset [0 .. size-1] must fail cleanly with zero OOB reads.
    for (size_t trunc = 0; trunc < valid.size(); ++trunc) {
        const auto res = MeshLoader::load_from_memory(
            std::span<const uint8_t>(valid.data(), trunc));
        EXPECT_TRUE(!res.ok);
    }

    // Trailing byte must fail exact-EOF check.
    std::vector<uint8_t> trailing = valid;
    trailing.push_back(0x99U);
    EXPECT_TRUE(!MeshLoader::load_from_memory(trailing).ok);

    // Negative object_count must fail cleanly.
    {
        SyntheticMeshWriter w;
        w.write_i32(-1);
        w.write_vec3(0, 0, 0);
        w.write_vec3(0, 0, 0);
        EXPECT_TRUE(!MeshLoader::load_from_memory(w.bytes()).ok);
    }

    // Zero or negative strip triangle_count must fail cleanly.
    {
        SyntheticMeshWriter w;
        w.write_i32(1);
        w.write_string("BadStrip");
        w.write_vec3(0, 0, 0);
        w.write_material(1, 1, 1, 1, "", 0);
        w.write_i32(1);  // strip_count = 1
        w.write_i32(0);  // invalid tri_count = 0
        w.write_vec3(0, 0, 0);
        w.write_vec3(0, 0, 0);
        EXPECT_TRUE(!MeshLoader::load_from_memory(w.bytes()).ok);
    }

    std::cout << "[PASS] test_mesh_truncation_and_corruption (" << valid.size()
              << " truncation offsets + 3 corruption cases)\n";
}

}  // namespace

int main() {
    test_synthetic_mesh_parse();
    test_synthetic_mesh_obj_export();
    test_mesh_truncation_and_corruption();

    if (g_failures > 0) {
        std::cerr << "\n[SUMMARY] FAILED with " << g_failures << " failure(s).\n";
        return 1;
    }

    std::cout << "\n[SUMMARY] ALL .MESH UNIT TESTS PASSED.\n";
    return 0;
}

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace hb::core {

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct ColorRGB {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
};

struct ColorRGBA {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float a = 1.0f;
};

struct BoundingBox {
    Vec3 min;
    Vec3 max;
};

/**
 * Global Vertex Buffer entry (32 bytes on disk: 8 IEEE-754 floats).
 * Coordinates are in Direct3D Left-Handed Y-up space (+X right, +Y up, +Z forward).
 * Texture UVs use D3D top-left origin (v = 1.0 - max_v).
 */
struct MeshVertex {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float nx = 0.0f;
    float ny = 0.0f;
    float nz = 0.0f;
    float u = 0.0f;
    float v = 0.0f;
};

struct Material {
    ColorRGBA ambient;
    ColorRGBA diffuse;
    ColorRGBA specular;
    ColorRGBA emissive;
    float power = 0.0f;
    bool has_reflection = false;
    bool has_texture = false;
    std::string texture_filename;
};

/** Section 1: Game entity / spawn / camera / factory reference point. */
struct RefPoint {
    std::string name;
    Vec3 position;
    Vec3 rotation;
    bool has_material = false;
    Material material;
};

/** Section 2: Path spline (e.g. CameraLocus, DAWGPATH1..3, BallPath). */
struct Spline {
    std::string name;
    std::vector<Vec3> points;
};

/** Section 3: Directional light (type == 0: DISTANTLIGHT). */
struct Light {
    int32_t type = 0;
    Vec3 position;
    Vec3 lookat;
    ColorRGB color;
};

/** Raw strip record inside an octree leaf geom (Section 6). */
struct TriangleStrip {
    int32_t triangle_count = 0;
    int32_t vertex_ref_offset = 0;
};

/** Render & collision classification flags derived from geom name prefix/tags. */
struct GeomFlags {
    bool has_named_prefix = false;  // name[1] == ':'
    bool interactive = false;       // N: prefix
    bool no_shadow = false;         // (NOSHADOW)
    bool is_decal = false;          // T: prefix
    bool is_alpha_test = false;     // N:GLASS prefix
    bool is_translucent = false;    // O: prefix
    bool no_render = false;         // E: prefix (invisible trigger zone)
    bool no_collide = false;        // (NOCOLLIDE) or NOCOLLIDE
    bool want_z = false;            // (WANTZ)
};

/** Geometry submesh stored inside an octree leaf node. */
struct MeshGeom {
    std::string name;
    GeomFlags flags;
    Material material;
    std::vector<TriangleStrip> strips;
    /** Expanded triangle-list indices (3 indices per triangle, alternating strip winding). */
    std::vector<uint32_t> indices;
    uint32_t triangle_count = 0;
};

/** Recursive octree node (Section 6). Leaf nodes have children.empty(). */
struct OctreeNode {
    BoundingBox bounds;
    std::vector<OctreeNode> children;
    /** Indices into MeshWorld::geoms for leaf nodes. */
    std::vector<uint32_t> geom_indices;
};

struct MeshWorld {
    std::vector<RefPoint> ref_points;
    std::vector<Spline> splines;
    std::vector<Light> lights;
    ColorRGB background_color;
    ColorRGB ambient_color;
    std::vector<MeshVertex> vertices;
    std::vector<MeshGeom> geoms;
    OctreeNode octree_root;
    BoundingBox computed_bounds;

    uint32_t octree_node_count = 0;
    uint32_t octree_leaf_count = 0;
    uint64_t total_strip_count = 0;
    uint64_t total_triangle_count = 0;
    uint64_t renderable_triangle_count = 0;
    size_t source_byte_size = 0;

    /** Collects sorted unique texture filenames referenced across RefPoints and Geoms. */
    [[nodiscard]] std::vector<std::string> unique_textures() const;
};

struct MeshWorldLoadResult {
    bool ok = false;
    std::string error;
    MeshWorld world;
};

class MeshWorldLoader {
public:
    /** Parses a .MESHWORLD binary buffer in memory using ARM64-safe BinaryReader. */
    [[nodiscard]] static MeshWorldLoadResult load_from_memory(std::span<const uint8_t> data);

    /** Loads a .MESHWORLD file from disk (uses SDL_LoadFile when SDL3 is enabled). */
    [[nodiscard]] static MeshWorldLoadResult load_from_file(const std::string& path);
};

}  // namespace hb::core

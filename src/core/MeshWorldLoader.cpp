#include "core/MeshWorldLoader.hpp"

#include "core/BinaryReader.hpp"

#ifdef HAMSTERBALL_HAS_SDL3
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_stdinc.h>
#endif

#include <algorithm>
#include <cctype>
#include <fstream>
#include <limits>
#include <set>
#include <string_view>

namespace hb::core {

namespace {

constexpr int32_t kMaxSectionCount = 1'000'000;
constexpr int32_t kMaxVertexCount = 5'000'000;
constexpr int32_t kMaxOctreeDepth = 64;
constexpr int32_t kLightTypeDistant = 0;

bool iequals_prefix(std::string_view text, std::string_view prefix) {
    if (text.size() < prefix.size()) {
        return false;
    }
    for (size_t i = 0; i < prefix.size(); ++i) {
        const auto a = static_cast<unsigned char>(text[i]);
        const auto b = static_cast<unsigned char>(prefix[i]);
        if (std::tolower(a) != std::tolower(b)) {
            return false;
        }
    }
    return true;
}

bool icontains(std::string_view haystack, std::string_view needle) {
    if (needle.empty()) {
        return true;
    }
    if (haystack.size() < needle.size()) {
        return false;
    }
    for (size_t i = 0; i <= haystack.size() - needle.size(); ++i) {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            const auto a = static_cast<unsigned char>(haystack[i + j]);
            const auto b = static_cast<unsigned char>(needle[j]);
            if (std::tolower(a) != std::tolower(b)) {
                match = false;
                break;
            }
        }
        if (match) {
            return true;
        }
    }
    return false;
}

GeomFlags classify_geom_name(std::string_view name) {
    GeomFlags flags;
    if (name.empty()) {
        return flags;
    }
    if (name.size() >= 2 && name[1] == ':') {
        flags.has_named_prefix = true;
    }
    if (iequals_prefix(name, "O:")) {
        flags.is_translucent = true;
    }
    if (iequals_prefix(name, "T:")) {
        flags.is_decal = true;
    }
    if (iequals_prefix(name, "N:GLASS")) {
        flags.is_alpha_test = true;
    }
    if (iequals_prefix(name, "E:")) {
        flags.no_render = true;
    }
    if (iequals_prefix(name, "N:")) {
        flags.interactive = true;
    }
    if (icontains(name, "(NOSHADOW)")) {
        flags.no_shadow = true;
    }
    // Original Level1.MESHWORLD contains typo "T:WarningDecalNOCOLLIDE)" without '('.
    if (icontains(name, "NOCOLLIDE")) {
        flags.no_collide = true;
    }
    if (icontains(name, "(WANTZ)")) {
        flags.want_z = true;
    }
    return flags;
}

bool read_vec3(BinaryReader& reader, Vec3& out) {
    return reader.read_f32(out.x) && reader.read_f32(out.y) && reader.read_f32(out.z);
}

bool read_color_rgb(BinaryReader& reader, ColorRGB& out) {
    return reader.read_f32(out.r) && reader.read_f32(out.g) && reader.read_f32(out.b);
}

bool read_color_rgba(BinaryReader& reader, ColorRGBA& out) {
    return reader.read_f32(out.r) && reader.read_f32(out.g) &&
           reader.read_f32(out.b) && reader.read_f32(out.a);
}

bool read_material(BinaryReader& reader, Material& mat, std::string& error) {
    if (!read_color_rgba(reader, mat.ambient) ||
        !read_color_rgba(reader, mat.diffuse) ||
        !read_color_rgba(reader, mat.specular) ||
        !read_color_rgba(reader, mat.emissive) ||
        !reader.read_f32(mat.power)) {
        error = "Failed reading material color/power fields: " + reader.last_error();
        return false;
    }

    int32_t has_reflection = 0;
    int32_t has_texture = 0;
    if (!reader.read_i32(has_reflection) || !reader.read_i32(has_texture)) {
        error = "Failed reading material reflection/texture flags: " + reader.last_error();
        return false;
    }

    mat.has_reflection = (has_reflection != 0);
    mat.has_texture = (has_texture != 0);
    mat.texture_filename.clear();

    if (mat.has_texture) {
        if (!reader.read_length_prefixed_string(mat.texture_filename)) {
            error = "Failed reading material texture filename: " + reader.last_error();
            return false;
        }
    }
    return true;
}

bool read_octree_node(BinaryReader& reader,
                      MeshWorld& world,
                      OctreeNode& node,
                      int32_t depth,
                      std::string& error) {
    if (depth > kMaxOctreeDepth) {
        error = "Octree recursion depth limit exceeded";
        return false;
    }

    ++world.octree_node_count;

    if (!read_vec3(reader, node.bounds.min) || !read_vec3(reader, node.bounds.max)) {
        error = "Failed reading octree node bounding box: " + reader.last_error();
        return false;
    }

    int32_t submesh_count = 0;
    if (!reader.read_i32(submesh_count)) {
        error = "Failed reading octree submesh_count: " + reader.last_error();
        return false;
    }
    if (submesh_count < 0 || submesh_count > 64) {
        error = "Invalid octree submesh_count: " + std::to_string(submesh_count);
        return false;
    }

    if (submesh_count > 0) {
        node.children.resize(static_cast<size_t>(submesh_count));
        for (int32_t i = 0; i < submesh_count; ++i) {
            if (!read_octree_node(reader, world, node.children[static_cast<size_t>(i)], depth + 1, error)) {
                return false;
            }
        }
        return true;
    }

    // Leaf node (submesh_count == 0): followed directly by geom_count (WorldMesh.cpp:280-281).
    ++world.octree_leaf_count;

    int32_t geom_count = 0;
    if (!reader.read_i32(geom_count)) {
        error = "Failed reading leaf geom_count: " + reader.last_error();
        return false;
    }
    if (geom_count < 0 || geom_count > kMaxSectionCount) {
        error = "Invalid leaf geom_count: " + std::to_string(geom_count);
        return false;
    }

    node.geom_indices.reserve(static_cast<size_t>(geom_count));

    for (int32_t g = 0; g < geom_count; ++g) {
        MeshGeom geom;
        if (!reader.read_length_prefixed_string(geom.name)) {
            error = "Failed reading geom name: " + reader.last_error();
            return false;
        }
        geom.flags = classify_geom_name(geom.name);

        if (!read_material(reader, geom.material, error)) {
            return false;
        }

        int32_t strip_count = 0;
        if (!reader.read_i32(strip_count)) {
            error = "Failed reading geom strip_count: " + reader.last_error();
            return false;
        }
        if (strip_count < 0 || strip_count > kMaxSectionCount) {
            error = "Invalid geom strip_count: " + std::to_string(strip_count);
            return false;
        }

        if (!reader.can_read(static_cast<size_t>(strip_count) * 8U)) {
            error = "Truncated strip list in geom '" + geom.name + "'";
            return false;
        }

        geom.strips.resize(static_cast<size_t>(strip_count));
        uint64_t geom_tris = 0;

        for (int32_t s = 0; s < strip_count; ++s) {
            TriangleStrip& strip = geom.strips[static_cast<size_t>(s)];
            if (!reader.read_i32(strip.triangle_count) ||
                !reader.read_i32(strip.vertex_ref_offset)) {
                error = "Failed reading strip record: " + reader.last_error();
                return false;
            }
            if (strip.triangle_count < 0 || strip.vertex_ref_offset < 0) {
                error = "Negative strip triangle_count or vertex_ref_offset in geom '" + geom.name + "'";
                return false;
            }
            if (strip.triangle_count > 0) {
                const uint64_t end_vertex =
                    static_cast<uint64_t>(strip.vertex_ref_offset) +
                    static_cast<uint64_t>(strip.triangle_count) + 2ULL;
                if (end_vertex > world.vertices.size()) {
                    error = "Strip vertex range [" + std::to_string(strip.vertex_ref_offset) +
                            ", " + std::to_string(end_vertex) + ") exceeds vertex_count (" +
                            std::to_string(world.vertices.size()) + ") in geom '" + geom.name + "'";
                    return false;
                }
                geom_tris += static_cast<uint64_t>(strip.triangle_count);
            }
        }

        if (geom_tris > static_cast<uint64_t>(std::numeric_limits<uint32_t>::max()) / 3ULL) {
            error = "Triangle count overflow in geom '" + geom.name + "'";
            return false;
        }

        geom.triangle_count = static_cast<uint32_t>(geom_tris);
        geom.indices.reserve(static_cast<size_t>(geom_tris) * 3U);

        // Expand D3DPT_TRIANGLESTRIP to triangle-list indices preserving front-face winding.
        for (const TriangleStrip& strip : geom.strips) {
            const auto base = static_cast<uint32_t>(strip.vertex_ref_offset);
            const auto tri_count = static_cast<uint32_t>(strip.triangle_count);
            for (uint32_t t = 0; t < tri_count; ++t) {
                if ((t & 1U) == 0U) {
                    geom.indices.push_back(base + t);
                    geom.indices.push_back(base + t + 1U);
                    geom.indices.push_back(base + t + 2U);
                } else {
                    geom.indices.push_back(base + t);
                    geom.indices.push_back(base + t + 2U);
                    geom.indices.push_back(base + t + 1U);
                }
            }
        }

        world.total_strip_count += static_cast<uint64_t>(strip_count);
        world.total_triangle_count += geom_tris;
        if (!geom.flags.no_render) {
            world.renderable_triangle_count += geom_tris;
        }

        const auto geom_index = static_cast<uint32_t>(world.geoms.size());
        world.geoms.push_back(std::move(geom));
        node.geom_indices.push_back(geom_index);
    }

    return true;
}

}  // namespace

std::vector<std::string> MeshWorld::unique_textures() const {
    std::set<std::string> unique_set;
    for (const RefPoint& rp : ref_points) {
        if (rp.has_material && rp.material.has_texture && !rp.material.texture_filename.empty()) {
            unique_set.insert(rp.material.texture_filename);
        }
    }
    for (const MeshGeom& geom : geoms) {
        if (geom.material.has_texture && !geom.material.texture_filename.empty()) {
            unique_set.insert(geom.material.texture_filename);
        }
    }
    return {unique_set.begin(), unique_set.end()};
}

MeshWorldLoadResult MeshWorldLoader::load_from_memory(std::span<const uint8_t> data) {
    MeshWorldLoadResult result;
    result.world.source_byte_size = data.size();

    if (data.size() < 4U) {
        result.error = "File too small to be a valid .MESHWORLD";
        return result;
    }

    BinaryReader reader(data);
    MeshWorld& world = result.world;

    // Section 1: Ref Points
    int32_t point_count = 0;
    if (!reader.read_i32(point_count)) {
        result.error = "Section 1: failed reading point_count: " + reader.last_error();
        return result;
    }
    if (point_count < 0 || point_count > kMaxSectionCount) {
        result.error = "Section 1: invalid point_count: " + std::to_string(point_count);
        return result;
    }

    world.ref_points.resize(static_cast<size_t>(point_count));
    for (int32_t i = 0; i < point_count; ++i) {
        RefPoint& rp = world.ref_points[static_cast<size_t>(i)];
        if (!reader.read_length_prefixed_string(rp.name)) {
            result.error = "Section 1: failed reading ref point name: " + reader.last_error();
            return result;
        }
        if (!read_vec3(reader, rp.position) || !read_vec3(reader, rp.rotation)) {
            result.error = "Section 1: failed reading ref point transform: " + reader.last_error();
            return result;
        }

        int32_t has_material = 0;
        if (!reader.read_i32(has_material)) {
            result.error = "Section 1: failed reading ref point has_material: " + reader.last_error();
            return result;
        }
        rp.has_material = (has_material != 0);
        if (rp.has_material) {
            if (!read_material(reader, rp.material, result.error)) {
                return result;
            }
        }
    }

    // Section 2: Splines
    int32_t spline_count = 0;
    if (!reader.read_i32(spline_count)) {
        result.error = "Section 2: failed reading spline_count: " + reader.last_error();
        return result;
    }
    if (spline_count < 0 || spline_count > kMaxSectionCount) {
        result.error = "Section 2: invalid spline_count: " + std::to_string(spline_count);
        return result;
    }

    world.splines.resize(static_cast<size_t>(spline_count));
    for (int32_t i = 0; i < spline_count; ++i) {
        Spline& spline = world.splines[static_cast<size_t>(i)];
        if (!reader.read_length_prefixed_string(spline.name)) {
            result.error = "Section 2: failed reading spline name: " + reader.last_error();
            return result;
        }

        int32_t spline_pt_count = 0;
        if (!reader.read_i32(spline_pt_count)) {
            result.error = "Section 2: failed reading spline point_count: " + reader.last_error();
            return result;
        }
        if (spline_pt_count < 0 || spline_pt_count > kMaxSectionCount) {
            result.error = "Section 2: invalid spline point_count: " + std::to_string(spline_pt_count);
            return result;
        }
        if (!reader.can_read(static_cast<size_t>(spline_pt_count) * 12U)) {
            result.error = "Section 2: truncated spline points for '" + spline.name + "'";
            return result;
        }

        spline.points.resize(static_cast<size_t>(spline_pt_count));
        for (int32_t p = 0; p < spline_pt_count; ++p) {
            if (!read_vec3(reader, spline.points[static_cast<size_t>(p)])) {
                result.error = "Section 2: failed reading spline point: " + reader.last_error();
                return result;
            }
        }
    }

    // Section 3: Lights
    int32_t light_count = 0;
    if (!reader.read_i32(light_count)) {
        result.error = "Section 3: failed reading light_count: " + reader.last_error();
        return result;
    }
    if (light_count < 0 || light_count > kMaxSectionCount) {
        result.error = "Section 3: invalid light_count: " + std::to_string(light_count);
        return result;
    }

    world.lights.resize(static_cast<size_t>(light_count));
    for (int32_t i = 0; i < light_count; ++i) {
        Light& light = world.lights[static_cast<size_t>(i)];
        if (!reader.read_i32(light.type)) {
            result.error = "Section 3: failed reading light type: " + reader.last_error();
            return result;
        }
        if (light.type != kLightTypeDistant) {
            result.error = "Section 3: unsupported light type: " + std::to_string(light.type);
            return result;
        }
        if (!read_vec3(reader, light.position) ||
            !read_vec3(reader, light.lookat) ||
            !read_color_rgb(reader, light.color)) {
            result.error = "Section 3: failed reading DISTANTLIGHT fields: " + reader.last_error();
            return result;
        }
    }

    // Section 4: Background & Ambient Colors
    if (!read_color_rgb(reader, world.background_color) ||
        !read_color_rgb(reader, world.ambient_color)) {
        result.error = "Section 4: failed reading background/ambient colors: " + reader.last_error();
        return result;
    }

    // Section 5: Global Vertex Buffer (32 bytes per vertex, parsed field-by-field)
    int32_t vertex_count = 0;
    if (!reader.read_i32(vertex_count)) {
        result.error = "Section 5: failed reading vertex_count: " + reader.last_error();
        return result;
    }
    if (vertex_count < 0 || vertex_count > kMaxVertexCount) {
        result.error = "Section 5: invalid vertex_count: " + std::to_string(vertex_count);
        return result;
    }
    if (!reader.can_read(static_cast<size_t>(vertex_count) * 32U)) {
        result.error = "Section 5: truncated vertex buffer (vertex_count=" +
                       std::to_string(vertex_count) + ")";
        return result;
    }

    world.vertices.resize(static_cast<size_t>(vertex_count));
    if (vertex_count > 0) {
        Vec3 vmin{std::numeric_limits<float>::infinity(),
                  std::numeric_limits<float>::infinity(),
                  std::numeric_limits<float>::infinity()};
        Vec3 vmax{-std::numeric_limits<float>::infinity(),
                  -std::numeric_limits<float>::infinity(),
                  -std::numeric_limits<float>::infinity()};

        for (int32_t i = 0; i < vertex_count; ++i) {
            MeshVertex& v = world.vertices[static_cast<size_t>(i)];
            if (!reader.read_f32(v.x) || !reader.read_f32(v.y) || !reader.read_f32(v.z) ||
                !reader.read_f32(v.nx) || !reader.read_f32(v.ny) || !reader.read_f32(v.nz) ||
                !reader.read_f32(v.u) || !reader.read_f32(v.v)) {
                result.error = "Section 5: failed reading vertex " + std::to_string(i) + ": " +
                               reader.last_error();
                return result;
            }
            vmin.x = std::min(vmin.x, v.x);
            vmin.y = std::min(vmin.y, v.y);
            vmin.z = std::min(vmin.z, v.z);
            vmax.x = std::max(vmax.x, v.x);
            vmax.y = std::max(vmax.y, v.y);
            vmax.z = std::max(vmax.z, v.z);
        }
        world.computed_bounds = {vmin, vmax};
    }

    // Section 6: Recursive Octree Mesh Dump
    if (!read_octree_node(reader, world, world.octree_root, 0, result.error)) {
        return result;
    }

    if (!reader.eof()) {
        result.error = "Trailing unread bytes after Section 6: consumed " +
                       std::to_string(reader.tell()) + " of " + std::to_string(reader.size()) +
                       " bytes";
        return result;
    }

    result.ok = true;
    return result;
}

MeshWorldLoadResult MeshWorldLoader::load_from_file(const std::string& path) {
    MeshWorldLoadResult result;

#ifdef HAMSTERBALL_HAS_SDL3
    size_t byte_size = 0;
    void* raw = SDL_LoadFile(path.c_str(), &byte_size);
    if (raw == nullptr) {
        result.error = std::string("SDL_LoadFile failed for '") + path + "': " + SDL_GetError();
        return result;
    }
    const auto* bytes = static_cast<const uint8_t*>(raw);
    result = load_from_memory(std::span<const uint8_t>(bytes, byte_size));
    SDL_free(raw);
    return result;
#else
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        result.error = "Failed to open file: '" + path + "'";
        return result;
    }
    const std::streampos end_pos = file.tellg();
    if (end_pos < 0) {
        result.error = "Failed to determine file size: '" + path + "'";
        return result;
    }
    const auto byte_size = static_cast<size_t>(end_pos);
    file.seekg(0, std::ios::beg);

    std::vector<uint8_t> buffer(byte_size);
    if (byte_size > 0) {
        // Read raw bytes into a byte buffer (never into a struct).
        file.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(byte_size));
        if (!file || static_cast<size_t>(file.gcount()) != byte_size) {
            result.error = "Failed to read complete file bytes: '" + path + "'";
            return result;
        }
    }
    return load_from_memory(buffer);
#endif
}

}  // namespace hb::core

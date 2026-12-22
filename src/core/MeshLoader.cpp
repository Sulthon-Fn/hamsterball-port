#include "core/MeshLoader.hpp"

#include "core/BinaryReader.hpp"

#ifdef HAMSTERBALL_HAS_SDL3
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_stdinc.h>
#endif

#include <algorithm>
#include <fstream>
#include <limits>
#include <set>

namespace hb::core {

namespace {

constexpr int32_t kMaxObjectCount = 10'000;
constexpr int32_t kMaxStripCount = 1'000'000;
constexpr int32_t kMaxStripTriangles = 1'000'000;

bool read_vec3(BinaryReader& reader, Vec3& out) {
    return reader.read_f32(out.x) && reader.read_f32(out.y) && reader.read_f32(out.z);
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
        error = "Failed reading .MESH material color/power fields: " + reader.last_error();
        return false;
    }

    int32_t has_reflection = 0;
    int32_t has_texture = 0;
    if (!reader.read_i32(has_reflection) || !reader.read_i32(has_texture)) {
        error = "Failed reading .MESH material flags: " + reader.last_error();
        return false;
    }

    mat.has_reflection = (has_reflection != 0);
    mat.has_texture = (has_texture != 0);
    mat.texture_filename.clear();

    if (mat.has_texture) {
        if (!reader.read_length_prefixed_string(mat.texture_filename)) {
            error = "Failed reading .MESH material texture filename: " + reader.last_error();
            return false;
        }
    }
    return true;
}

}  // namespace

std::vector<std::string> MeshModel::unique_textures() const {
    std::set<std::string> unique_set;
    for (const MeshSubObject& obj : objects) {
        if (obj.material.has_texture && !obj.material.texture_filename.empty()) {
            unique_set.insert(obj.material.texture_filename);
        }
    }
    return {unique_set.begin(), unique_set.end()};
}

MeshLoadResult MeshLoader::load_from_memory(std::span<const uint8_t> data) {
    MeshLoadResult result;
    result.model.source_byte_size = data.size();

    // Minimum valid .MESH: 4-byte object_count + 24-byte trailing Cube bounding box.
    if (data.size() < 28U) {
        result.error = "File too small to be a valid .MESH (minimum 28 bytes)";
        return result;
    }

    BinaryReader reader(data);
    MeshModel& model = result.model;

    int32_t object_count = 0;
    if (!reader.read_i32(object_count)) {
        result.error = "Failed reading .MESH object_count: " + reader.last_error();
        return result;
    }
    if (object_count < 0 || object_count > kMaxObjectCount) {
        result.error = "Invalid .MESH object_count: " + std::to_string(object_count);
        return result;
    }

    Vec3 vmin{std::numeric_limits<float>::infinity(),
              std::numeric_limits<float>::infinity(),
              std::numeric_limits<float>::infinity()};
    Vec3 vmax{-std::numeric_limits<float>::infinity(),
              -std::numeric_limits<float>::infinity(),
              -std::numeric_limits<float>::infinity()};
    bool has_any_vertex = false;

    model.objects.resize(static_cast<size_t>(object_count));

    for (int32_t obj_idx = 0; obj_idx < object_count; ++obj_idx) {
        MeshSubObject& obj = model.objects[static_cast<size_t>(obj_idx)];

        if (!reader.read_length_prefixed_string(obj.name)) {
            result.error = "Sub-object " + std::to_string(obj_idx) +
                           ": failed reading name: " + reader.last_error();
            return result;
        }

        if (!read_vec3(reader, obj.pivot)) {
            result.error = "Sub-object '" + obj.name +
                           "': failed reading pivot: " + reader.last_error();
            return result;
        }

        if (!read_material(reader, obj.material, result.error)) {
            return result;
        }

        int32_t strip_count = 0;
        if (!reader.read_i32(strip_count)) {
            result.error = "Sub-object '" + obj.name +
                           "': failed reading strip_count: " + reader.last_error();
            return result;
        }
        if (strip_count < 0 || strip_count > kMaxStripCount) {
            result.error = "Sub-object '" + obj.name +
                           "': invalid strip_count: " + std::to_string(strip_count);
            return result;
        }

        obj.strip_count = static_cast<uint32_t>(strip_count);
        uint64_t obj_tris = 0;

        for (int32_t s = 0; s < strip_count; ++s) {
            int32_t tri_count = 0;
            if (!reader.read_i32(tri_count)) {
                result.error = "Sub-object '" + obj.name + "' strip " + std::to_string(s) +
                               ": failed reading triangle_count: " + reader.last_error();
                return result;
            }
            if (tri_count <= 0 || tri_count > kMaxStripTriangles) {
                result.error = "Sub-object '" + obj.name + "' strip " + std::to_string(s) +
                               ": invalid triangle_count: " + std::to_string(tri_count);
                return result;
            }

            const auto vert_count = static_cast<size_t>(tri_count) + 2U;
            if (!reader.can_read(vert_count * 32U)) {
                result.error = "Sub-object '" + obj.name + "' strip " + std::to_string(s) +
                               ": truncated inline vertex data (" + std::to_string(vert_count) +
                               " vertices)";
                return result;
            }

            const size_t base_index_sz = obj.vertices.size();
            if (base_index_sz + vert_count >
                static_cast<size_t>(std::numeric_limits<uint32_t>::max())) {
                result.error = "Sub-object '" + obj.name + "': vertex index overflow";
                return result;
            }

            const auto base = static_cast<uint32_t>(base_index_sz);
            obj.vertices.reserve(base_index_sz + vert_count);

            for (size_t v_i = 0; v_i < vert_count; ++v_i) {
                MeshVertex v;
                if (!reader.read_f32(v.x) || !reader.read_f32(v.y) || !reader.read_f32(v.z) ||
                    !reader.read_f32(v.nx) || !reader.read_f32(v.ny) || !reader.read_f32(v.nz) ||
                    !reader.read_f32(v.u) || !reader.read_f32(v.v)) {
                    result.error = "Sub-object '" + obj.name +
                                   "': failed reading inline vertex: " + reader.last_error();
                    return result;
                }
                vmin.x = std::min(vmin.x, v.x);
                vmin.y = std::min(vmin.y, v.y);
                vmin.z = std::min(vmin.z, v.z);
                vmax.x = std::max(vmax.x, v.x);
                vmax.y = std::max(vmax.y, v.y);
                vmax.z = std::max(vmax.z, v.z);
                has_any_vertex = true;
                obj.vertices.push_back(v);
            }

            // Expand D3DPT_TRIANGLESTRIP into triangle-list indices preserving CW front-face winding.
            const auto u_tris = static_cast<uint32_t>(tri_count);
            obj.indices.reserve(obj.indices.size() + static_cast<size_t>(u_tris) * 3U);
            for (uint32_t t = 0; t < u_tris; ++t) {
                if ((t & 1U) == 0U) {
                    obj.indices.push_back(base + t);
                    obj.indices.push_back(base + t + 1U);
                    obj.indices.push_back(base + t + 2U);
                } else {
                    obj.indices.push_back(base + t);
                    obj.indices.push_back(base + t + 2U);
                    obj.indices.push_back(base + t + 1U);
                }
            }

            obj_tris += static_cast<uint64_t>(u_tris);
        }

        if (obj_tris > static_cast<uint64_t>(std::numeric_limits<uint32_t>::max())) {
            result.error = "Sub-object '" + obj.name + "': triangle count overflow";
            return result;
        }
        obj.triangle_count = static_cast<uint32_t>(obj_tris);

        model.total_strip_count += static_cast<uint64_t>(strip_count);
        model.total_vertex_count += obj.vertices.size();
        model.total_triangle_count += obj_tris;
    }

    // Trailing 24-byte Cube bounding box (MeshExport.cpp:255).
    if (!read_vec3(reader, model.file_bounds.min) ||
        !read_vec3(reader, model.file_bounds.max)) {
        result.error = "Failed reading trailing .MESH bounding box: " + reader.last_error();
        return result;
    }

    if (!reader.eof()) {
        result.error = "Trailing unread bytes after .MESH bounding box: consumed " +
                       std::to_string(reader.tell()) + " of " + std::to_string(reader.size()) +
                       " bytes";
        return result;
    }

    if (has_any_vertex) {
        model.computed_bounds = {vmin, vmax};
    }

    result.ok = true;
    return result;
}

MeshLoadResult MeshLoader::load_from_file(const std::string& path) {
    MeshLoadResult result;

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

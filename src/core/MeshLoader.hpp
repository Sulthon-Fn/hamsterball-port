#pragma once

#include "core/MeshWorldLoader.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace hb::core {

/** A single renderable piece inside a .MESH model file (with inline strip vertices). */
struct MeshSubObject {
    std::string name;
    /** Raw 3DS Max pivot exported by MeshExport (NodeEnumerator.cpp:243-245). */
    Vec3 pivot;
    Material material;
    std::vector<MeshVertex> vertices;
    /** Expanded triangle-list indices local to this sub-object's `vertices` array. */
    std::vector<uint32_t> indices;
    uint32_t strip_count = 0;
    uint32_t triangle_count = 0;
};

/** Complete parsed .MESH 3D model (Sphere, Hamster, 8Ball, Sawblade, etc.). */
struct MeshModel {
    std::vector<MeshSubObject> objects;
    /** Bounding box trailer read from the final 24 bytes of the file. */
    BoundingBox file_bounds;
    /** Bounding box recomputed directly from all parsed vertex positions. */
    BoundingBox computed_bounds;

    uint64_t total_strip_count = 0;
    uint64_t total_vertex_count = 0;
    uint64_t total_triangle_count = 0;
    size_t source_byte_size = 0;

    /** Collects sorted unique texture filenames referenced across all sub-objects. */
    [[nodiscard]] std::vector<std::string> unique_textures() const;
};

struct MeshLoadResult {
    bool ok = false;
    std::string error;
    MeshModel model;
};

class MeshLoader {
public:
    /** Parses a .MESH binary buffer in memory using ARM64-safe BinaryReader. */
    [[nodiscard]] static MeshLoadResult load_from_memory(std::span<const uint8_t> data);

    /** Loads a .MESH file from disk (uses SDL_LoadFile when SDL3 is enabled). */
    [[nodiscard]] static MeshLoadResult load_from_file(const std::string& path);
};

}  // namespace hb::core

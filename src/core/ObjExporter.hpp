#pragma once

#include "core/MeshLoader.hpp"
#include "core/MeshWorldLoader.hpp"

#include <string>

namespace hb::core {

struct ObjExportOptions {
    bool include_triggers = false;  // Skip invisible E: trigger volumes by default
    bool write_mtl = true;          // Write companion .mtl next to .obj
    bool flip_v_for_obj = true;     // Convert D3D top-left V to OBJ bottom-left (1.0 - v)
};

struct ObjExportResult {
    bool ok = false;
    std::string error;
    std::string mtl_path;
    size_t exported_geoms = 0;
    size_t exported_triangles = 0;
};

/**
 * Exports a parsed MeshWorld (.MESHWORLD) or MeshModel (.MESH) to Wavefront
 * OBJ (+ optional MTL) for visual inspection in browser/Android/Blender viewers.
 */
class ObjExporter {
public:
    [[nodiscard]] static ObjExportResult export_to_file(const MeshWorld& world,
                                                        const std::string& obj_path,
                                                        const ObjExportOptions& options = {});

    [[nodiscard]] static ObjExportResult export_to_file(const MeshModel& model,
                                                        const std::string& obj_path,
                                                        const ObjExportOptions& options = {});
};

}  // namespace hb::core

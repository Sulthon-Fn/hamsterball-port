#include "core/ObjExporter.hpp"

#include <cctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <unordered_map>

namespace hb::core {

namespace {

std::string sanitize_identifier(const std::string& raw, const std::string& fallback) {
    std::string out;
    out.reserve(raw.size());
    for (char ch : raw) {
        const auto c = static_cast<unsigned char>(ch);
        if (std::isalnum(c) || ch == '_' || ch == '-' || ch == '.') {
            out.push_back(ch);
        } else {
            out.push_back('_');
        }
    }
    return out.empty() ? fallback : out;
}

std::string material_key(const Material& m) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(3)
        << m.ambient.r << "," << m.ambient.g << "," << m.ambient.b << ","
        << m.diffuse.r << "," << m.diffuse.g << "," << m.diffuse.b << "," << m.diffuse.a << ","
        << m.specular.r << "," << m.specular.g << "," << m.specular.b << ","
        << m.power << "," << (m.has_texture ? m.texture_filename : "");
    return oss.str();
}

}  // namespace

ObjExportResult ObjExporter::export_to_file(const MeshWorld& world,
                                            const std::string& obj_path,
                                            const ObjExportOptions& options) {
    ObjExportResult result;
    namespace fs = std::filesystem;

    const fs::path obj_fs_path(obj_path);
    if (obj_fs_path.has_parent_path()) {
        std::error_code ec;
        fs::create_directories(obj_fs_path.parent_path(), ec);
    }

    std::ofstream obj(obj_fs_path, std::ios::out | std::ios::trunc);
    if (!obj.is_open()) {
        result.error = "Failed to open OBJ output path: '" + obj_path + "'";
        return result;
    }

    std::ofstream mtl;
    std::string mtl_filename;
    if (options.write_mtl) {
        fs::path mtl_fs_path = obj_fs_path;
        mtl_fs_path.replace_extension(".mtl");
        result.mtl_path = mtl_fs_path.string();
        mtl_filename = mtl_fs_path.filename().string();
        mtl.open(mtl_fs_path, std::ios::out | std::ios::trunc);
        if (!mtl.is_open()) {
            result.error = "Failed to open MTL output path: '" + result.mtl_path + "'";
            return result;
        }
        mtl << "# Hamsterball Native Port - Wavefront MTL\n"
            << std::fixed << std::setprecision(4);
    }

    obj << "# Hamsterball Native Port - Wavefront OBJ\n"
        << "# Vertices: " << world.vertices.size()
        << " | Geoms: " << world.geoms.size()
        << " | Total Triangles: " << world.total_triangle_count << "\n";
    if (options.write_mtl) {
        obj << "mtllib " << mtl_filename << "\n";
    }
    obj << std::fixed << std::setprecision(6);

    // Emit global vertex attributes (1-indexed in Wavefront OBJ).
    for (const MeshVertex& v : world.vertices) {
        obj << "v " << v.x << " " << v.y << " " << v.z << "\n";
    }
    for (const MeshVertex& v : world.vertices) {
        const float out_v = options.flip_v_for_obj ? (1.0f - v.v) : v.v;
        obj << "vt " << v.u << " " << out_v << "\n";
    }
    for (const MeshVertex& v : world.vertices) {
        obj << "vn " << v.nx << " " << v.ny << " " << v.nz << "\n";
    }

    std::unordered_map<std::string, std::string> mat_names;
    size_t mat_counter = 0;

    for (size_t g_idx = 0; g_idx < world.geoms.size(); ++g_idx) {
        const MeshGeom& geom = world.geoms[g_idx];
        if (geom.indices.empty()) {
            continue;
        }
        if (geom.flags.no_render && !options.include_triggers) {
            continue;
        }

        const std::string group_name =
            sanitize_identifier(geom.name, "geom_" + std::to_string(g_idx));
        obj << "\ng " << group_name << "_" << g_idx << "\n";

        if (options.write_mtl) {
            const std::string key = material_key(geom.material);
            auto it = mat_names.find(key);
            std::string mname;
            if (it == mat_names.end()) {
                mname = "mat_" + std::to_string(mat_counter++);
                if (geom.material.has_texture && !geom.material.texture_filename.empty()) {
                    mname += "_" + sanitize_identifier(geom.material.texture_filename, "tex");
                }
                mat_names.emplace(key, mname);

                const Material& m = geom.material;
                mtl << "\nnewmtl " << mname << "\n"
                    << "Ka " << m.ambient.r << " " << m.ambient.g << " " << m.ambient.b << "\n"
                    << "Kd " << m.diffuse.r << " " << m.diffuse.g << " " << m.diffuse.b << "\n"
                    << "Ks " << m.specular.r << " " << m.specular.g << " " << m.specular.b << "\n"
                    << "Ke " << m.emissive.r << " " << m.emissive.g << " " << m.emissive.b << "\n"
                    << "Ns " << m.power << "\n"
                    << "d " << m.diffuse.a << "\n";
                if (m.has_texture && !m.texture_filename.empty()) {
                    mtl << "map_Kd " << m.texture_filename << "\n";
                }
            } else {
                mname = it->second;
            }
            obj << "usemtl " << mname << "\n";
        }

        for (size_t i = 0; i + 2 < geom.indices.size(); i += 3) {
            const uint32_t i0 = geom.indices[i] + 1U;
            const uint32_t i1 = geom.indices[i + 1] + 1U;
            const uint32_t i2 = geom.indices[i + 2] + 1U;
            obj << "f " << i0 << "/" << i0 << "/" << i0 << " "
                << i1 << "/" << i1 << "/" << i1 << " "
                << i2 << "/" << i2 << "/" << i2 << "\n";
            ++result.exported_triangles;
        }
        ++result.exported_geoms;
    }

    if (!obj.good() || (options.write_mtl && !mtl.good())) {
        result.error = "I/O error while writing OBJ/MTL output";
        return result;
    }

    result.ok = true;
    return result;
}

ObjExportResult ObjExporter::export_to_file(const MeshModel& model,
                                            const std::string& obj_path,
                                            const ObjExportOptions& options) {
    ObjExportResult result;
    namespace fs = std::filesystem;

    const fs::path obj_fs_path(obj_path);
    if (obj_fs_path.has_parent_path()) {
        std::error_code ec;
        fs::create_directories(obj_fs_path.parent_path(), ec);
    }

    std::ofstream obj(obj_fs_path, std::ios::out | std::ios::trunc);
    if (!obj.is_open()) {
        result.error = "Failed to open OBJ output path: '" + obj_path + "'";
        return result;
    }

    std::ofstream mtl;
    std::string mtl_filename;
    if (options.write_mtl) {
        fs::path mtl_fs_path = obj_fs_path;
        mtl_fs_path.replace_extension(".mtl");
        result.mtl_path = mtl_fs_path.string();
        mtl_filename = mtl_fs_path.filename().string();
        mtl.open(mtl_fs_path, std::ios::out | std::ios::trunc);
        if (!mtl.is_open()) {
            result.error = "Failed to open MTL output path: '" + result.mtl_path + "'";
            return result;
        }
        mtl << "# Hamsterball Native Port - Wavefront MTL (.MESH)\n"
            << std::fixed << std::setprecision(4);
    }

    obj << "# Hamsterball Native Port - Wavefront OBJ (.MESH)\n"
        << "# Sub-objects: " << model.objects.size()
        << " | Vertices: " << model.total_vertex_count
        << " | Triangles: " << model.total_triangle_count << "\n";
    if (options.write_mtl) {
        obj << "mtllib " << mtl_filename << "\n";
    }
    obj << std::fixed << std::setprecision(6);

    // Emit vertices across all sub-objects sequentially (tracking global 1-based base offset).
    for (const MeshSubObject& sub : model.objects) {
        for (const MeshVertex& v : sub.vertices) {
            obj << "v " << v.x << " " << v.y << " " << v.z << "\n";
        }
    }
    for (const MeshSubObject& sub : model.objects) {
        for (const MeshVertex& v : sub.vertices) {
            const float out_v = options.flip_v_for_obj ? (1.0f - v.v) : v.v;
            obj << "vt " << v.u << " " << out_v << "\n";
        }
    }
    for (const MeshSubObject& sub : model.objects) {
        for (const MeshVertex& v : sub.vertices) {
            obj << "vn " << v.nx << " " << v.ny << " " << v.nz << "\n";
        }
    }

    std::unordered_map<std::string, std::string> mat_names;
    size_t mat_counter = 0;
    size_t vertex_offset = 0;

    for (size_t idx = 0; idx < model.objects.size(); ++idx) {
        const MeshSubObject& sub = model.objects[idx];
        if (!sub.indices.empty()) {
            const std::string group_name =
                sanitize_identifier(sub.name, "object_" + std::to_string(idx));
            obj << "\ng " << group_name << "_" << idx << "\n";

            if (options.write_mtl) {
                const std::string key = material_key(sub.material);
                auto it = mat_names.find(key);
                std::string mname;
                if (it == mat_names.end()) {
                    mname = "mat_" + std::to_string(mat_counter++);
                    if (sub.material.has_texture && !sub.material.texture_filename.empty()) {
                        mname += "_" + sanitize_identifier(sub.material.texture_filename, "tex");
                    }
                    mat_names.emplace(key, mname);

                    const Material& m = sub.material;
                    mtl << "\nnewmtl " << mname << "\n"
                        << "Ka " << m.ambient.r << " " << m.ambient.g << " " << m.ambient.b << "\n"
                        << "Kd " << m.diffuse.r << " " << m.diffuse.g << " " << m.diffuse.b << "\n"
                        << "Ks " << m.specular.r << " " << m.specular.g << " " << m.specular.b << "\n"
                        << "Ke " << m.emissive.r << " " << m.emissive.g << " " << m.emissive.b << "\n"
                        << "Ns " << m.power << "\n"
                        << "d " << m.diffuse.a << "\n";
                    if (m.has_texture && !m.texture_filename.empty()) {
                        mtl << "map_Kd " << m.texture_filename << "\n";
                    }
                } else {
                    mname = it->second;
                }
                obj << "usemtl " << mname << "\n";
            }

            for (size_t i = 0; i + 2 < sub.indices.size(); i += 3) {
                const uint64_t i0 = vertex_offset + sub.indices[i] + 1U;
                const uint64_t i1 = vertex_offset + sub.indices[i + 1] + 1U;
                const uint64_t i2 = vertex_offset + sub.indices[i + 2] + 1U;
                obj << "f " << i0 << "/" << i0 << "/" << i0 << " "
                    << i1 << "/" << i1 << "/" << i1 << " "
                    << i2 << "/" << i2 << "/" << i2 << "\n";
                ++result.exported_triangles;
            }
            ++result.exported_geoms;
        }
        vertex_offset += sub.vertices.size();
    }

    if (!obj.good() || (options.write_mtl && !mtl.good())) {
        result.error = "I/O error while writing OBJ/MTL output";
        return result;
    }

    result.ok = true;
    return result;
}

}  // namespace hb::core

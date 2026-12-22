#include "core/MeshLoader.hpp"
#include "core/ObjExporter.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;

std::string to_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::map<std::string, std::string> index_textures_dir(const fs::path& textures_dir) {
    std::map<std::string, std::string> index;
    std::error_code ec;
    if (textures_dir.empty() || !fs::exists(textures_dir, ec) ||
        !fs::is_directory(textures_dir, ec)) {
        return index;
    }
    for (const auto& entry : fs::directory_iterator(textures_dir, ec)) {
        if (entry.is_regular_file(ec)) {
            const std::string fname = entry.path().filename().string();
            index[to_lower(fname)] = fname;
        }
    }
    return index;
}

/**
 * Unused beta .MESH files shipped in original Hamsterball whose textures were
 * omitted from the retail Textures/ folder (never loaded by Hamsterball.exe;
 * verified via absence of .cached files and App_ResourceLoader manifest).
 */
bool is_known_unused_beta_mesh(const std::string& filename) {
    const std::string lower = to_lower(filename);
    return lower == "eye.mesh" || lower == "mouse.mesh";
}

void print_usage(const char* argv0) {
    std::cout << "mesh_inspect - Hamsterball Native Port Headless .MESH CLI Inspector\n"
              << "Usage:\n"
              << "  " << argv0 << " <file.MESH> [options]\n"
              << "  " << argv0 << " --verify-all <MeshesDir> [--textures <TexturesDir>] [--strict-textures]\n"
              << "\nOptions:\n"
              << "  --export-obj <output.obj>   Export .MESH geometry to Wavefront OBJ (+MTL)\n"
              << "  --textures <dir>            Optional Textures/ directory for existence check\n"
              << "  --strict-textures           Treat missing textures on unused beta meshes as errors\n"
              << "  -h, --help                  Show this help message\n";
}

int run_verify_all(const fs::path& meshes_dir,
                   const fs::path& textures_dir,
                   bool strict_textures) {
    std::error_code ec;
    if (!fs::exists(meshes_dir, ec) || !fs::is_directory(meshes_dir, ec)) {
        std::cerr << "[ERROR] Directory not found: " << meshes_dir.string() << "\n";
        return 1;
    }

    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(meshes_dir, ec)) {
        if (entry.is_regular_file(ec) &&
            to_lower(entry.path().extension().string()) == ".mesh") {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());

    const auto tex_index = index_textures_dir(textures_dir);
    size_t passed = 0;
    size_t failed = 0;
    size_t missing_active_tex = 0;
    size_t missing_beta_tex = 0;
    uint64_t total_objects = 0;
    uint64_t total_strips = 0;
    uint64_t total_verts = 0;
    uint64_t total_tris = 0;

    for (const auto& file : files) {
        const std::string fname = file.filename().string();
        const auto res = hb::core::MeshLoader::load_from_file(file.string());
        if (!res.ok) {
            std::cerr << "[FAIL] " << fname << ": " << res.error << "\n";
            ++failed;
            continue;
        }

        ++passed;
        total_objects += res.model.objects.size();
        total_strips += res.model.total_strip_count;
        total_verts += res.model.total_vertex_count;
        total_tris += res.model.total_triangle_count;

        if (!tex_index.empty()) {
            for (const auto& tex : res.model.unique_textures()) {
                if (tex_index.find(to_lower(tex)) == tex_index.end()) {
                    if (is_known_unused_beta_mesh(fname)) {
                        std::cout << "[WARN - UNUSED BETA] " << fname
                                  << " references missing texture '" << tex << "'\n";
                        ++missing_beta_tex;
                    } else {
                        std::cerr << "[MISSING TEX] " << fname << " -> " << tex << "\n";
                        ++missing_active_tex;
                    }
                }
            }
        }
    }

    std::cout << "============================================================\n"
              << "mesh_inspect --verify-all Summary\n"
              << "============================================================\n"
              << "Directory                 : " << meshes_dir.string() << "\n"
              << "Files Passed (Exact EOF)  : " << passed << " / " << files.size() << "\n"
              << "Files Failed              : " << failed << "\n"
              << "Total Sub-Objects         : " << total_objects << "\n"
              << "Total Strips              : " << total_strips << "\n"
              << "Total Vertices            : " << total_verts << "\n"
              << "Total Triangles           : " << total_tris << "\n"
              << "Missing Textures (Active) : " << missing_active_tex << "\n"
              << "Missing Textures (Beta)   : " << missing_beta_tex << "\n"
              << "============================================================\n";

    const bool tex_ok = (missing_active_tex == 0) && (!strict_textures || missing_beta_tex == 0);
    return (failed == 0 && tex_ok) ? 0 : 1;
}

int inspect_single(const std::string& input_path,
                   const std::string& export_obj_path,
                   const fs::path& textures_dir) {
    const auto res = hb::core::MeshLoader::load_from_file(input_path);
    if (!res.ok) {
        std::cerr << "[ERROR] Failed to parse '" << input_path << "': " << res.error << "\n";
        return 1;
    }

    const hb::core::MeshModel& m = res.model;
    const auto textures = m.unique_textures();
    const auto tex_index = index_textures_dir(textures_dir);

    std::cout << "============================================================\n"
              << "mesh_inspect - .MESH Parse Report\n"
              << "============================================================\n"
              << "File                : " << input_path << "\n"
              << "File Size           : " << m.source_byte_size << " bytes (Exact EOF: OK)\n"
              << "Sub-Object Count    : " << m.objects.size() << "\n"
              << "Total Strips        : " << m.total_strip_count << "\n"
              << "Total Vertices      : " << m.total_vertex_count << "\n"
              << "Total Triangles     : " << m.total_triangle_count << "\n"
              << std::fixed << std::setprecision(3)
              << "File Bounds Min     : (" << m.file_bounds.min.x << ", "
              << m.file_bounds.min.y << ", " << m.file_bounds.min.z << ")\n"
              << "File Bounds Max     : (" << m.file_bounds.max.x << ", "
              << m.file_bounds.max.y << ", " << m.file_bounds.max.z << ")\n"
              << "Computed Bounds Min : (" << m.computed_bounds.min.x << ", "
              << m.computed_bounds.min.y << ", " << m.computed_bounds.min.z << ")\n"
              << "Computed Bounds Max : (" << m.computed_bounds.max.x << ", "
              << m.computed_bounds.max.y << ", " << m.computed_bounds.max.z << ")\n"
              << "------------------------------------------------------------\n"
              << "Sub-Objects (" << m.objects.size() << "):\n";

    for (size_t i = 0; i < m.objects.size(); ++i) {
        const auto& sub = m.objects[i];
        std::cout << "  [" << i << "] '" << sub.name << "'"
                  << " | strips=" << sub.strip_count
                  << " verts=" << sub.vertices.size()
                  << " tris=" << sub.triangle_count
                  << " refl=" << (sub.material.has_reflection ? 1 : 0)
                  << " pivot=(" << std::setprecision(2)
                  << sub.pivot.x << ", " << sub.pivot.y << ", " << sub.pivot.z << ")";
        if (sub.material.has_texture) {
            std::cout << " tex=" << sub.material.texture_filename;
        }
        std::cout << "\n";
    }

    std::cout << "------------------------------------------------------------\n"
              << "Textures (" << textures.size() << "):\n";
    for (const auto& tex : textures) {
        std::cout << "  - " << tex;
        if (!tex_index.empty()) {
            const auto it = tex_index.find(to_lower(tex));
            if (it == tex_index.end()) {
                std::cout << " [MISSING]";
            } else if (it->second != tex) {
                std::cout << " [OK -> " << it->second << "]";
            } else {
                std::cout << " [OK]";
            }
        }
        std::cout << "\n";
    }
    std::cout << "============================================================\n";

    if (!export_obj_path.empty()) {
        hb::core::ObjExportOptions opts;
        opts.write_mtl = true;
        opts.flip_v_for_obj = true;

        const auto exp = hb::core::ObjExporter::export_to_file(m, export_obj_path, opts);
        if (!exp.ok) {
            std::cerr << "[ERROR] OBJ export failed: " << exp.error << "\n";
            return 1;
        }
        std::cout << "[OBJ EXPORT] Wrote " << exp.exported_geoms << " sub-object(s), "
                  << exp.exported_triangles << " triangle(s) -> " << export_obj_path
                  << " (MTL: " << exp.mtl_path << ")\n";
    }

    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        print_usage(argv[0]);
        return 1;
    }

    std::string input_path;
    std::string verify_dir;
    std::string export_obj_path;
    fs::path textures_dir;
    bool strict_textures = false;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            print_usage(argv[0]);
            return 0;
        } else if (arg == "--verify-all" && i + 1 < argc) {
            verify_dir = argv[++i];
        } else if (arg == "--export-obj" && i + 1 < argc) {
            export_obj_path = argv[++i];
        } else if (arg == "--textures" && i + 1 < argc) {
            textures_dir = argv[++i];
        } else if (arg == "--strict-textures") {
            strict_textures = true;
        } else if (!arg.empty() && arg[0] != '-' && input_path.empty()) {
            input_path = arg;
        } else {
            std::cerr << "Unknown or incomplete argument: " << arg << "\n";
            print_usage(argv[0]);
            return 1;
        }
    }

    if (!verify_dir.empty()) {
        return run_verify_all(verify_dir, textures_dir, strict_textures);
    }
    if (!input_path.empty()) {
        return inspect_single(input_path, export_obj_path, textures_dir);
    }

    print_usage(argv[0]);
    return 1;
}

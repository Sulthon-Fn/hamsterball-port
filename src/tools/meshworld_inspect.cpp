#include "core/MeshWorldLoader.hpp"
#include "core/ObjExporter.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <map>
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

void print_usage(const char* argv0) {
    std::cout << "meshworld_inspect - Hamsterball Native Port Headless CLI Inspector\n"
              << "Usage:\n"
              << "  " << argv0 << " <file.MESHWORLD> [options]\n"
              << "  " << argv0 << " --verify-all <LevelsDir> [--textures <TexturesDir>]\n"
              << "\nOptions:\n"
              << "  --export-obj <output.obj>   Export level geometry to Wavefront OBJ (+MTL)\n"
              << "  --include-triggers          Include invisible E: trigger geoms in OBJ export\n"
              << "  --textures <dir>            Optional Textures/ directory for existence check\n"
              << "  --max-entities <N>          Max Ref Points to print in detail (default: 30)\n"
              << "  -h, --help                  Show this help message\n";
}

int run_verify_all(const fs::path& levels_dir, const fs::path& textures_dir) {
    std::error_code ec;
    if (!fs::exists(levels_dir, ec) || !fs::is_directory(levels_dir, ec)) {
        std::cerr << "[ERROR] Directory not found: " << levels_dir.string() << "\n";
        return 1;
    }

    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(levels_dir, ec)) {
        if (entry.is_regular_file(ec) &&
            to_lower(entry.path().extension().string()) == ".meshworld") {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());

    const auto tex_index = index_textures_dir(textures_dir);
    size_t passed = 0;
    size_t failed = 0;
    size_t missing_tex = 0;
    uint64_t total_geoms = 0;
    uint64_t total_verts = 0;
    uint64_t total_tris = 0;

    for (const auto& file : files) {
        const auto res = hb::core::MeshWorldLoader::load_from_file(file.string());
        if (!res.ok) {
            std::cerr << "[FAIL] " << file.filename().string() << ": " << res.error << "\n";
            ++failed;
            continue;
        }
        ++passed;
        total_geoms += res.world.geoms.size();
        total_verts += res.world.vertices.size();
        total_tris += res.world.total_triangle_count;

        if (!tex_index.empty()) {
            for (const auto& tex : res.world.unique_textures()) {
                if (tex_index.find(to_lower(tex)) == tex_index.end()) {
                    std::cerr << "[MISSING TEX] " << file.filename().string()
                              << " -> " << tex << "\n";
                    ++missing_tex;
                }
            }
        }
    }

    std::cout << "============================================================\n"
              << "meshworld_inspect --verify-all Summary\n"
              << "============================================================\n"
              << "Directory       : " << levels_dir.string() << "\n"
              << "Files Passed    : " << passed << " / " << files.size() << "\n"
              << "Files Failed    : " << failed << "\n"
              << "Total Meshes    : " << total_geoms << "\n"
              << "Total Vertices  : " << total_verts << "\n"
              << "Total Triangles : " << total_tris << "\n"
              << "Missing Textures: " << missing_tex << "\n"
              << "============================================================\n";

    return (failed == 0 && missing_tex == 0) ? 0 : 1;
}

int inspect_single(const std::string& input_path,
                   const std::string& export_obj_path,
                   bool include_triggers,
                   const fs::path& textures_dir,
                   size_t max_entities) {
    const auto res = hb::core::MeshWorldLoader::load_from_file(input_path);
    if (!res.ok) {
        std::cerr << "[ERROR] Failed to parse '" << input_path << "': " << res.error << "\n";
        return 1;
    }

    const hb::core::MeshWorld& w = res.world;
    const auto textures = w.unique_textures();
    const auto tex_index = index_textures_dir(textures_dir);

    uint32_t opaque_count = 0;
    uint32_t translucent_count = 0;
    uint32_t decal_count = 0;
    uint32_t trigger_count = 0;
    for (const auto& g : w.geoms) {
        if (g.flags.no_render) {
            ++trigger_count;
        } else if (g.flags.is_decal) {
            ++decal_count;
        } else if (g.flags.is_translucent || g.flags.is_alpha_test) {
            ++translucent_count;
        } else {
            ++opaque_count;
        }
    }

    std::cout << "============================================================\n"
              << "meshworld_inspect - Parse Report\n"
              << "============================================================\n"
              << "File                : " << input_path << "\n"
              << "File Size           : " << w.source_byte_size << " bytes (Exact EOF: OK)\n"
              << "Octree Nodes        : " << w.octree_node_count
              << " (Leaves: " << w.octree_leaf_count << ")\n"
              << "Mesh / Geom Count   : " << w.geoms.size()
              << " [Opaque=" << opaque_count
              << ", Translucent=" << translucent_count
              << ", Decal=" << decal_count
              << ", Trigger(E:)=" << trigger_count << "]\n"
              << "Vertex Count        : " << w.vertices.size() << "\n"
              << "Strip Count         : " << w.total_strip_count << "\n"
              << "Triangle Count      : " << w.total_triangle_count
              << " (Renderable: " << w.renderable_triangle_count << ")\n"
              << std::fixed << std::setprecision(3)
              << "Background RGB      : (" << w.background_color.r << ", "
              << w.background_color.g << ", " << w.background_color.b << ")\n"
              << "Ambient RGB         : (" << w.ambient_color.r << ", "
              << w.ambient_color.g << ", " << w.ambient_color.b << ")\n"
              << "Bounds Min          : (" << w.computed_bounds.min.x << ", "
              << w.computed_bounds.min.y << ", " << w.computed_bounds.min.z << ")\n"
              << "Bounds Max          : (" << w.computed_bounds.max.x << ", "
              << w.computed_bounds.max.y << ", " << w.computed_bounds.max.z << ")\n";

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

    std::cout << "------------------------------------------------------------\n"
              << "Entities / Ref Points (" << w.ref_points.size() << "):\n";
    const size_t shown = std::min(w.ref_points.size(), max_entities);
    for (size_t i = 0; i < shown; ++i) {
        const auto& rp = w.ref_points[i];
        std::cout << "  [" << std::setw(2) << i << "] " << rp.name
                  << "  pos=(" << std::setprecision(1)
                  << rp.position.x << ", " << rp.position.y << ", " << rp.position.z << ")"
                  << "  rot=(" << rp.rotation.x << ", " << rp.rotation.y << ", "
                  << rp.rotation.z << ")";
        if (rp.has_material && rp.material.has_texture) {
            std::cout << "  tex=" << rp.material.texture_filename;
        }
        std::cout << "\n";
    }
    if (w.ref_points.size() > shown) {
        std::cout << "  ... (" << (w.ref_points.size() - shown)
                  << " more entities; use --max-entities to expand)\n";
    }

    std::cout << "Splines (" << w.splines.size() << "):\n";
    for (const auto& sp : w.splines) {
        std::cout << "  - " << sp.name << " (" << sp.points.size() << " points)\n";
    }

    std::cout << "Lights (" << w.lights.size() << "):\n";
    for (size_t i = 0; i < w.lights.size(); ++i) {
        const auto& l = w.lights[i];
        std::cout << "  [" << i << "] type=" << l.type
                  << " pos=(" << l.position.x << ", " << l.position.y << ", " << l.position.z << ")"
                  << " lookat=(" << l.lookat.x << ", " << l.lookat.y << ", " << l.lookat.z << ")"
                  << " rgb=(" << std::setprecision(2)
                  << l.color.r << ", " << l.color.g << ", " << l.color.b << ")\n";
    }
    std::cout << "============================================================\n";

    if (!export_obj_path.empty()) {
        hb::core::ObjExportOptions opts;
        opts.include_triggers = include_triggers;
        opts.write_mtl = true;
        opts.flip_v_for_obj = true;

        const auto exp = hb::core::ObjExporter::export_to_file(w, export_obj_path, opts);
        if (!exp.ok) {
            std::cerr << "[ERROR] OBJ export failed: " << exp.error << "\n";
            return 1;
        }
        std::cout << "[OBJ EXPORT] Wrote " << exp.exported_geoms << " geom(s), "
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
    bool include_triggers = false;
    size_t max_entities = 30;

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
        } else if (arg == "--include-triggers") {
            include_triggers = true;
        } else if (arg == "--max-entities" && i + 1 < argc) {
            max_entities = static_cast<size_t>(std::max(0, std::stoi(argv[++i])));
        } else if (!arg.empty() && arg[0] != '-' && input_path.empty()) {
            input_path = arg;
        } else {
            std::cerr << "Unknown or incomplete argument: " << arg << "\n";
            print_usage(argv[0]);
            return 1;
        }
    }

    if (!verify_dir.empty()) {
        return run_verify_all(verify_dir, textures_dir);
    }
    if (!input_path.empty()) {
        return inspect_single(input_path, export_obj_path, include_triggers,
                              textures_dir, max_entities);
    }

    print_usage(argv[0]);
    return 1;
}

#include "camera/FollowCamera.hpp"
#include "camera/FreeCamera.hpp"
#include "core/MeshLoader.hpp"
#include "core/MeshWorldLoader.hpp"
#include "input/InputMapper.hpp"
#include "physics/BallPhysics.hpp"
#include "physics/CollisionWorld.hpp"
#include "render/SceneRenderer.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace {

struct AppOptions {
    std::string level_path;
    std::string textures_dir;
    std::string meshes_dir;
    std::string screenshot_path;
    int width = 1280;
    int height = 720;
    bool use_free_camera = false;
    bool override_orbit_angle = false;
    float orbit_angle = 0.64f;
    bool override_orbit_dist = false;
    float orbit_dist = 420.0f;
    int sim_ticks = 60;
    float sim_input_x = 0.0f;
    float sim_input_y = 0.0f;
    bool show_triggers = false;
    bool wireframe = false;
};

std::string to_lower_str(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string resolve_file_ci(const std::string& dir, const std::string& filename) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path direct = fs::path(dir) / filename;
    if (fs::exists(direct, ec)) {
        return direct.string();
    }
    const std::string target = to_lower_str(filename);
    if (fs::exists(dir, ec) && fs::is_directory(dir, ec)) {
        for (const auto& entry : fs::directory_iterator(dir, ec)) {
            if (entry.is_regular_file(ec) &&
                to_lower_str(entry.path().filename().string()) == target) {
                return entry.path().string();
            }
        }
    }
    return direct.string();
}

void print_usage(const char* argv0) {
    std::cout << "Usage: " << argv0 << " [options]\n"
              << "  --level <path.MESHWORLD>   Level file to load\n"
              << "  --textures <dir>           Textures directory (.jpg/.png/.bmp)\n"
              << "  --meshes <dir>             Meshes directory (Sphere.MESH, Hamster-*.MESH)\n"
              << "  --camera <follow|free>     Initial camera mode (default: follow)\n"
              << "  --orbit-angle <rad>        Override FollowCamera orbit angle\n"
              << "  --orbit-dist <units>       Override FollowCamera orbit distance\n"
              << "  --sim-ticks <N>            Run N fixed 100Hz ticks before screenshot (default: 60)\n"
              << "  --sim-input-x <float>      Synthetic input X [-1..1] during --sim-ticks\n"
              << "  --sim-input-y <float>      Synthetic input Y [-1..1] during --sim-ticks\n"
              << "  --width <px>               Viewport width (default: 1280)\n"
              << "  --height <px>              Viewport height (default: 720)\n"
              << "  --show-triggers            Overlay E: trigger volume wireframes\n"
              << "  --wireframe                Overlay triangle wireframes\n"
              << "  --screenshot <out.png>     Render offscreen screenshot and exit\n";
}

bool parse_args(int argc, char** argv, AppOptions& opts) {
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        auto next_val = [&](std::string& dst) -> bool {
            if (i + 1 >= argc) {
                std::cerr << "Missing value after " << arg << "\n";
                return false;
            }
            dst = argv[++i];
            return true;
        };

        std::string val;
        if (arg == "--level") {
            if (!next_val(opts.level_path)) return false;
        } else if (arg == "--textures") {
            if (!next_val(opts.textures_dir)) return false;
        } else if (arg == "--meshes") {
            if (!next_val(opts.meshes_dir)) return false;
        } else if (arg == "--screenshot") {
            if (!next_val(opts.screenshot_path)) return false;
        } else if (arg == "--camera") {
            if (!next_val(val)) return false;
            opts.use_free_camera = (to_lower_str(val) == "free");
        } else if (arg == "--orbit-angle") {
            if (!next_val(val)) return false;
            opts.orbit_angle = std::strtof(val.c_str(), nullptr);
            opts.override_orbit_angle = true;
        } else if (arg == "--orbit-dist") {
            if (!next_val(val)) return false;
            opts.orbit_dist = std::strtof(val.c_str(), nullptr);
            opts.override_orbit_dist = true;
        } else if (arg == "--sim-ticks") {
            if (!next_val(val)) return false;
            opts.sim_ticks = std::max(0, std::atoi(val.c_str()));
        } else if (arg == "--sim-input-x") {
            if (!next_val(val)) return false;
            opts.sim_input_x = std::strtof(val.c_str(), nullptr);
        } else if (arg == "--sim-input-y") {
            if (!next_val(val)) return false;
            opts.sim_input_y = std::strtof(val.c_str(), nullptr);
        } else if (arg == "--width") {
            if (!next_val(val)) return false;
            opts.width = std::max(64, std::atoi(val.c_str()));
        } else if (arg == "--height") {
            if (!next_val(val)) return false;
            opts.height = std::max(64, std::atoi(val.c_str()));
        } else if (arg == "--show-triggers") {
            opts.show_triggers = true;
        } else if (arg == "--wireframe") {
            opts.wireframe = true;
        } else if (arg == "--help" || arg == "-h") {
            print_usage(argv[0]);
            std::exit(0);
        }
    }
    return !opts.level_path.empty();
}

}  // namespace

int main(int argc, char** argv) {
    AppOptions opts;
    if (!parse_args(argc, argv, opts)) {
        print_usage(argv[0]);
        return 1;
    }

    // 1. Load .MESHWORLD level
    const auto world_res = hb::core::MeshWorldLoader::load_from_file(opts.level_path);
    if (!world_res.ok) {
        std::cerr << "[Error] Failed to load level '" << opts.level_path << "': "
                  << world_res.error << "\n";
        return 1;
    }

    // 2. Build physics CollisionWorld & spawn ball at START1-1
    hb::physics::CollisionWorld collision_world;
    collision_world.build_from_meshworld(world_res.world);

    hb::physics::BallState ball;
    const auto spawn_opt = collision_world.find_spawn_position(ball.radius);
    const hb::math::Vec3 spawn_pos = spawn_opt.value_or(hb::math::Vec3{0.0f, 50.0f, 0.0f});
    hb::physics::BallPhysics::reset(ball, spawn_pos);

    // 3. Configure FollowCamera & FreeCamera
    hb::camera::FollowCamera follow_cam;
    follow_cam.configure_for_world(world_res.world, opts.level_path);
    if (opts.override_orbit_angle || opts.override_orbit_dist) {
        const float ang = opts.override_orbit_angle ? opts.orbit_angle : follow_cam.orbit_angle();
        const float dist = opts.override_orbit_dist ? opts.orbit_dist : follow_cam.orbit_distance();
        follow_cam.set_orbit(ang, dist);
    }
    follow_cam.snap_to(ball.display_pos);

    hb::camera::FreeCamera free_cam;
    free_cam.look_at(follow_cam.eye(), follow_cam.target());

    // 4. Initialize SDL3 + OpenGL ES 3.0 context
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        std::cerr << "[Error] SDL_Init failed: " << SDL_GetError() << "\n";
        return 1;
    }

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);

    const bool offscreen_mode = !opts.screenshot_path.empty();
    const SDL_WindowFlags win_flags =
        SDL_WINDOW_OPENGL | (offscreen_mode ? SDL_WINDOW_HIDDEN : SDL_WINDOW_RESIZABLE);

    SDL_Window* window = SDL_CreateWindow("Hamsterball Native Port (M2)",
                                          opts.width, opts.height, win_flags);
    if (window == nullptr) {
        std::cerr << "[Error] SDL_CreateWindow failed: " << SDL_GetError() << "\n";
        SDL_Quit();
        return 1;
    }

    SDL_GLContext gl_ctx = SDL_GL_CreateContext(window);
    if (gl_ctx == nullptr) {
        std::cerr << "[Error] SDL_GL_CreateContext (GLES 3.0) failed: " << SDL_GetError() << "\n";
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    SDL_GL_MakeCurrent(window, gl_ctx);
    SDL_GL_SetSwapInterval(offscreen_mode ? 0 : 1);

    // 5. Initialize SceneRenderer & upload level + Sphere.MESH + Hamster-*.MESH
    hb::render::SceneRenderer renderer;
    std::string err;
    if (!renderer.init(opts.textures_dir, err)) {
        std::cerr << "[Error] SceneRenderer::init failed: " << err << "\n";
        SDL_GL_DestroyContext(gl_ctx);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    if (!renderer.upload_world(world_res.world, err)) {
        std::cerr << "[Error] SceneRenderer::upload_world failed: " << err << "\n";
        renderer.shutdown();
        SDL_GL_DestroyContext(gl_ctx);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }

    hb::render::GpuMeshModel gpu_sphere;
    hb::render::GpuMeshModel gpu_hamster_waiting;
    hb::render::GpuMeshModel gpu_hamster_trot[3];

    auto load_gpu_mesh = [&](const std::string& name, hb::render::GpuMeshModel& dst) {
        if (opts.meshes_dir.empty()) {
            return;
        }
        const std::string path = resolve_file_ci(opts.meshes_dir, name);
        const auto mres = hb::core::MeshLoader::load_from_file(path);
        if (!mres.ok) {
            std::cerr << "[Warn] Could not load mesh '" << path << "': " << mres.error << "\n";
            return;
        }
        std::string uerr;
        if (!renderer.upload_mesh_model(mres.model, dst, uerr)) {
            std::cerr << "[Warn] Could not upload mesh '" << path << "': " << uerr << "\n";
        }
    };

    load_gpu_mesh("Sphere.MESH", gpu_sphere);
    load_gpu_mesh("Hamster-Waiting.MESH", gpu_hamster_waiting);
    load_gpu_mesh("Hamster-Trot1.MESH", gpu_hamster_trot[0]);
    load_gpu_mesh("Hamster-Trot2.MESH", gpu_hamster_trot[1]);
    load_gpu_mesh("Hamster-Trot3.MESH", gpu_hamster_trot[2]);

    hb::render::RenderSettings render_settings;
    render_settings.mode = opts.wireframe ? hb::render::RenderMode::TexturedWireframe
                                          : hb::render::RenderMode::TexturedLit;
    render_settings.show_triggers = opts.show_triggers;

    auto build_ball_instances = [&](float interp_alpha) {
        std::vector<hb::render::MeshInstance> instances;
        const hb::render::GpuMeshModel* hamster_gpu = &gpu_hamster_waiting;
        if (ball.hamster_frame == hb::physics::HamsterAnimFrame::Trot1 && gpu_hamster_trot[0].valid()) {
            hamster_gpu = &gpu_hamster_trot[0];
        } else if (ball.hamster_frame == hb::physics::HamsterAnimFrame::Trot2 && gpu_hamster_trot[1].valid()) {
            hamster_gpu = &gpu_hamster_trot[1];
        } else if (ball.hamster_frame == hb::physics::HamsterAnimFrame::Trot3 && gpu_hamster_trot[2].valid()) {
            hamster_gpu = &gpu_hamster_trot[2];
        }

        if (hamster_gpu->valid()) {
            instances.push_back(hb::render::MeshInstance{
                hamster_gpu,
                ball.hamster_model_matrix(interp_alpha),
                ball.alpha,
                false,
            });
        }
        if (gpu_sphere.valid()) {
            instances.push_back(hb::render::MeshInstance{
                &gpu_sphere,
                ball.sphere_model_matrix(interp_alpha),
                0.42f * ball.alpha,
                true,  // Translucent glass shell so Hamster inside is clearly visible
            });
        }
        return instances;
    };

    // 6. Offscreen verification screenshot path
    if (offscreen_mode) {
        hb::input::InputMapper mapper;
        for (int t = 0; t < opts.sim_ticks; ++t) {
            if (std::abs(opts.sim_input_x) > 1e-4f || std::abs(opts.sim_input_y) > 1e-4f) {
                hb::input::InputState2D s;
                const float len = std::hypot(opts.sim_input_x, opts.sim_input_y);
                s.move_x = opts.sim_input_x / len;
                s.move_y = opts.sim_input_y / len;
                s.analog_strength = std::clamp(len, 0.0f, 1.0f);
                s.force_scale = mapper.config().keyboard_force_scale;
                s.source = hb::input::InputSourceKind::Keyboard;
                const auto wf = hb::input::InputMapper::project_to_world_force(
                    s, follow_cam.right_vector(), follow_cam.forward_vector(), ball.up_dir());
                hb::physics::BallPhysics::apply_force_v2(ball, wf.direction, wf.magnitude);
            }
            hb::physics::BallPhysics::step_fixed(ball, collision_world);
            if (ball.needs_respawn) {
                hb::physics::BallPhysics::respawn_at_safespot(ball, collision_world);
            }
            follow_cam.update(ball.display_pos, hb::physics::BallState::kFixedDt);
        }

        const float aspect = static_cast<float>(opts.width) / static_cast<float>(opts.height);
        hb::render::CameraView cam_view;
        if (opts.use_free_camera) {
            cam_view.view_proj = free_cam.view_proj_matrix(aspect);
            cam_view.camera_pos = free_cam.position();
        } else {
            cam_view.view_proj = follow_cam.view_proj_matrix(aspect);
            cam_view.camera_pos = follow_cam.eye();
        }

        const auto instances = build_ball_instances(1.0f);
        renderer.render(cam_view, opts.width, opts.height, instances, render_settings);

        const std::string ext = to_lower_str(std::filesystem::path(opts.screenshot_path).extension().string());
        const bool ok = (ext == ".bmp")
                            ? renderer.save_framebuffer_bmp(opts.width, opts.height, opts.screenshot_path, err)
                            : renderer.save_framebuffer_png(opts.width, opts.height, opts.screenshot_path, err);
        if (!ok) {
            std::cerr << "[Error] Screenshot failed: " << err << "\n";
        } else {
            std::cout << "[Screenshot] Saved '" << opts.screenshot_path << "' ("
                      << opts.width << "x" << opts.height << ")\n"
                      << "  Ball pos   : (" << ball.position.x << ", " << ball.position.y << ", " << ball.position.z << ")\n"
                      << "  Camera eye : (" << cam_view.camera_pos.x << ", " << cam_view.camera_pos.y << ", " << cam_view.camera_pos.z << ")\n"
                      << "  Textures   : loaded=" << renderer.textures().loaded_count()
                      << " missing=" << renderer.textures().missing_count() << "\n";
        }

        renderer.destroy_mesh_model(gpu_sphere);
        renderer.destroy_mesh_model(gpu_hamster_waiting);
        for (auto& t : gpu_hamster_trot) {
            renderer.destroy_mesh_model(t);
        }
        renderer.shutdown();
        SDL_GL_DestroyContext(gl_ctx);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return ok ? 0 : 1;
    }

    // 7. Interactive gameplay / debug loop
    hb::input::InputMapper input_mapper;
    SDL_Gamepad* active_gamepad = nullptr;
    int gp_count = 0;
    if (SDL_JoystickID* ids = SDL_GetGamepads(&gp_count)) {
        if (gp_count > 0) {
            active_gamepad = SDL_OpenGamepad(ids[0]);
        }
        SDL_free(ids);
    }

    bool running = true;
    bool use_free_cam = opts.use_free_camera;
    bool right_drag = false;
    float physics_accum = 0.0f;
    uint64_t last_ticks = SDL_GetPerformanceCounter();
    const double perf_freq = static_cast<double>(SDL_GetPerformanceFrequency());

    while (running) {
        const uint64_t now = SDL_GetPerformanceCounter();
        const float frame_dt = static_cast<float>(static_cast<double>(now - last_ticks) / perf_freq);
        last_ticks = now;

        input_mapper.begin_tick();

        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT) {
                running = false;
                break;
            }
            if (ev.type == SDL_EVENT_KEY_DOWN && !ev.key.repeat) {
                if (ev.key.scancode == SDL_SCANCODE_F1 || ev.key.scancode == SDL_SCANCODE_C) {
                    use_free_cam = !use_free_cam;
                    if (use_free_cam) {
                        free_cam.look_at(follow_cam.eye(), follow_cam.target());
                    }
                    continue;
                }
                if (ev.key.scancode == SDL_SCANCODE_T) {
                    render_settings.show_triggers = !render_settings.show_triggers;
                    continue;
                }
            }
            if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN && ev.button.button == SDL_BUTTON_RIGHT) {
                right_drag = true;
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_UP && ev.button.button == SDL_BUTTON_RIGHT) {
                right_drag = false;
            } else if (ev.type == SDL_EVENT_MOUSE_MOTION && use_free_cam && right_drag) {
                free_cam.rotate(ev.motion.xrel, ev.motion.yrel);
                continue;
            }

            if (!use_free_cam) {
                input_mapper.process_sdl_event(ev, right_drag);
            }
        }

        if (use_free_cam) {
            const bool* keys = SDL_GetKeyboardState(nullptr);
            const float fwd = (keys[SDL_SCANCODE_W] ? 1.0f : 0.0f) - (keys[SDL_SCANCODE_S] ? 1.0f : 0.0f);
            const float right = (keys[SDL_SCANCODE_D] ? 1.0f : 0.0f) - (keys[SDL_SCANCODE_A] ? 1.0f : 0.0f);
            const float up = (keys[SDL_SCANCODE_E] ? 1.0f : 0.0f) - (keys[SDL_SCANCODE_Q] ? 1.0f : 0.0f);
            free_cam.move(fwd, right, up, frame_dt, keys[SDL_SCANCODE_LSHIFT]);
        } else {
            input_mapper.poll_sdl_gamepad(active_gamepad);
            const auto in_2d = input_mapper.sample();
            if (in_2d.respawn_pressed) {
                hb::physics::BallPhysics::respawn_at_safespot(ball, collision_world);
                follow_cam.snap_to(ball.display_pos);
            }
            const auto wf = hb::input::InputMapper::project_to_world_force(
                in_2d, follow_cam.right_vector(), follow_cam.forward_vector(), ball.up_dir());

            const int steps = hb::physics::BallPhysics::advance_frame(
                ball, collision_world, frame_dt, physics_accum, wf.direction, wf.magnitude);
            for (int s = 0; s < steps; ++s) {
                if (ball.needs_respawn) {
                    hb::physics::BallPhysics::respawn_at_safespot(ball, collision_world);
                }
                follow_cam.update(ball.display_pos, hb::physics::BallState::kFixedDt);
            }
        }

        int win_w = opts.width;
        int win_h = opts.height;
        SDL_GetWindowSizeInPixels(window, &win_w, &win_h);
        const float aspect = static_cast<float>(std::max(win_w, 1)) /
                             static_cast<float>(std::max(win_h, 1));
        const float interp = std::clamp(physics_accum / hb::physics::BallState::kFixedDt, 0.0f, 1.0f);

        hb::render::CameraView cam_view;
        if (use_free_cam) {
            cam_view.view_proj = free_cam.view_proj_matrix(aspect);
            cam_view.camera_pos = free_cam.position();
        } else {
            cam_view.view_proj = follow_cam.view_proj_matrix(aspect);
            cam_view.camera_pos = follow_cam.eye();
        }

        renderer.render(cam_view, win_w, win_h, build_ball_instances(interp), render_settings);
        SDL_GL_SwapWindow(window);
    }

    if (active_gamepad != nullptr) {
        SDL_CloseGamepad(active_gamepad);
    }
    renderer.destroy_mesh_model(gpu_sphere);
    renderer.destroy_mesh_model(gpu_hamster_waiting);
    for (auto& t : gpu_hamster_trot) {
        renderer.destroy_mesh_model(t);
    }
    renderer.shutdown();
    SDL_GL_DestroyContext(gl_ctx);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}

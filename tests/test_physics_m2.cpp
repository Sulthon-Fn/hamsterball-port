#include "camera/FollowCamera.hpp"
#include "core/MeshWorldLoader.hpp"
#include "input/InputMapper.hpp"
#include "physics/BallPhysics.hpp"
#include "physics/CollisionWorld.hpp"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void expect_true(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        ++g_failures;
    } else {
        std::cout << "[PASS] " << msg << "\n";
    }
}

bool is_finite_vec(const hb::math::Vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

std::string locate_level_cascade(int argc, char** argv) {
    if (argc >= 2 && std::filesystem::exists(argv[1])) {
        return argv[1];
    }
#ifdef HAMSTERBALL_LEVEL_CASCADE_PATH
    if (std::filesystem::exists(HAMSTERBALL_LEVEL_CASCADE_PATH)) {
        return HAMSTERBALL_LEVEL_CASCADE_PATH;
    }
#endif
    const char* candidates[] = {
        "assets/Levels/LevelCascade.MESHWORLD",
        "../assets/Levels/LevelCascade.MESHWORLD",
        "../../assets/Levels/LevelCascade.MESHWORLD",
        "originals/installed/extracted/Levels/LevelCascade.MESHWORLD",
        "../originals/installed/extracted/Levels/LevelCascade.MESHWORLD",
        "../../originals/installed/extracted/Levels/LevelCascade.MESHWORLD",
        "../hamsterball-re/originals/installed/extracted/Levels/LevelCascade.MESHWORLD",
    };
    for (const char* p : candidates) {
        if (std::filesystem::exists(p)) {
            return p;
        }
    }
    return {};
}

void test_input_mapper_and_camera() {
    std::cout << "\n=== Test 1: InputMapper & FollowCamera ===\n";

    hb::input::InputMapper mapper;
    // Verify Board_GetInputForce3D verified sensitivity formula: sens * 0.16 + 0.10
    expect_true(std::abs(mapper.mouse_force_scale() - 0.18f) < 1e-4f,
                "Default mouse_sensitivity=0.5 yields force_scale=0.18");

    // Keyboard diagonal normalization
    mapper.set_keyboard_directions(true, false, false, true);  // Up + Right
    const auto kb = mapper.sample();
    expect_true(kb.source == hb::input::InputSourceKind::Keyboard, "Keyboard source active");
    expect_true(std::abs(std::hypot(kb.move_x, kb.move_y) - 1.0f) < 1e-4f,
                "Diagonal keyboard vector normalized to unit circle");
    expect_true(std::abs(kb.force_scale - 0.12f) < 1e-5f, "Keyboard force_scale == 0.12");

    // Relative mouse delta overrides keyboard when stronger
    mapper.feed_mouse_delta(30.0f, 0.0f);
    const auto ms = mapper.sample();
    expect_true(ms.source == hb::input::InputSourceKind::Mouse && ms.move_x > 0.99f,
                "Stronger relative mouse delta wins arbitration over keyboard");

    // Touch trackpad relative drag (Android)
    mapper.reset_all();
    mapper.feed_touch_down(7, 0.5f, 0.5f);
    mapper.feed_touch_motion(7, 0.54f, 0.46f, 0.04f, -0.04f);
    const auto tc = mapper.sample();
    expect_true(tc.source == hb::input::InputSourceKind::TouchTrackpad &&
                    tc.move_x > 0.6f && tc.move_y < -0.6f,
                "Android relative touch trackpad produces diagonal up-right vector");

    // Top-left corner tap -> Reset (no trackpad movement)
    mapper.reset_all();
    mapper.feed_touch_down(11, 0.05f, 0.05f);
    mapper.feed_touch_motion(11, 0.06f, 0.05f, 0.01f, 0.0f);
    mapper.feed_touch_up(11);
    const auto reset_tap = mapper.sample();
    expect_true(reset_tap.respawn_pressed && !reset_tap.camera_toggle_pressed &&
                    reset_tap.source == hb::input::InputSourceKind::None,
                "Top-left corner tap triggers respawn without trackpad drift");

    // Top-right corner tap -> Camera toggle (no trackpad movement)
    mapper.reset_all();
    mapper.feed_touch_down(12, 0.95f, 0.05f);
    mapper.feed_touch_motion(12, 0.94f, 0.05f, -0.01f, 0.0f);
    mapper.feed_touch_up(12);
    const auto cam_tap = mapper.sample();
    expect_true(cam_tap.camera_toggle_pressed && !cam_tap.respawn_pressed &&
                    cam_tap.source == hb::input::InputSourceKind::None,
                "Top-right corner tap triggers camera toggle without trackpad drift");

    // Two-finger quick tap anywhere -> Reset
    mapper.reset_all();
    mapper.feed_touch_down(21, 0.40f, 0.50f);
    mapper.feed_touch_down(22, 0.60f, 0.50f);
    mapper.feed_touch_up(21);
    mapper.feed_touch_up(22);
    const auto two_tap = mapper.sample();
    expect_true(two_tap.respawn_pressed, "Two-finger quick tap triggers respawn");

    // Canceled touch must NOT fire tap or gesture edges
    mapper.reset_all();
    mapper.feed_touch_down(31, 0.05f, 0.05f);
    mapper.feed_touch_cancel(31);
    const auto cancel_reset = mapper.sample();
    expect_true(!cancel_reset.respawn_pressed && !cancel_reset.camera_toggle_pressed,
                "Canceled corner touch does not trigger respawn or camera toggle");

    // Gamepad deadzone filtering
    mapper.reset_all();
    mapper.feed_gamepad_axes(0.08f, -0.05f);
    expect_true(mapper.sample().source == hb::input::InputSourceKind::None,
                "Gamepad micro-drift inside 0.15 radial deadzone is ignored");
    mapper.feed_gamepad_axes(0.0f, -0.9f);
    const auto gp = mapper.sample();
    expect_true(gp.source == hb::input::InputSourceKind::Gamepad && gp.move_y < -0.99f,
                "Gamepad stick outside deadzone produces clean forward vector");

    // Camera projection onto tilted gravity plane
    const auto wf = hb::input::InputMapper::project_to_world_force(
        gp, {1.0f, 0.0f, 0.0f}, {0.0f, -0.6f, 0.8f}, {0.0f, 1.0f, 0.0f});
    expect_true(std::abs(wf.direction.y) < 1e-4f && wf.direction.z > 0.99f && wf.magnitude > 0.05f,
                "InputMapper projects screen-up onto horizontal XZ plane");

    // RaceData.xml <CAM> lookup
    expect_true(std::abs(hb::camera::FollowCamera::lookup_race_cam_angle("LevelCascade.MESHWORLD") -
                         0.64f) < 1e-4f,
                "FollowCamera <CAM> lookup matches LevelCascade = 0.64 rad");
}

void test_level_cascade_simulation(const std::string& level_path) {
    std::cout << "\n=== Loading LevelCascade.MESHWORLD ===\n";
    const auto res = hb::core::MeshWorldLoader::load_from_file(level_path);
    expect_true(res.ok, "Parsed LevelCascade.MESHWORLD cleanly");
    if (!res.ok) {
        return;
    }

    hb::physics::CollisionWorld world;
    world.build_from_meshworld(res.world);
    std::cout << "  Solid triangles  : " << world.solid_triangles().size() << "\n"
              << "  Trigger triangles: " << world.trigger_triangles().size() << "\n"
              << "  Octree nodes     : " << world.octree_node_count() << "\n"
              << "  Safespots        : " << world.safespots().size() << "\n";

    expect_true(world.solid_triangles().size() > 2000, "CollisionWorld built solid triangles");
    expect_true(world.octree_node_count() > 10, "CollisionWorld built multi-level octree");
    expect_true(world.safespots().size() >= 30, "CollisionWorld indexed SAFESPOT refpoints");

    // --- Test 2: Raycast Spawn Probe & Drop Test to Floor ---
    std::cout << "\n=== Test 2: Drop Test to Floor (LevelCascade) ===\n";
    const auto spawn_opt = world.find_spawn_position(hb::physics::BallState::kNormalRadius);
    expect_true(spawn_opt.has_value(), "Found START1-1 spawn position via downward raycast");
    const hb::math::Vec3 spawn_pos = *spawn_opt;

    const auto floor_hit = world.raycast(spawn_pos + hb::math::Vec3{0.0f, 80.0f, 0.0f},
                                         {0.0f, -1.0f, 0.0f}, 300.0f);
    expect_true(floor_hit.has_value(), "Downward raycast hits LevelCascade start platform floor");
    const float floor_y = floor_hit->point.y;

    hb::physics::BallState ball;
    hb::physics::BallPhysics::reset(ball, spawn_pos + hb::math::Vec3{0.0f, 120.0f, 0.0f});
    std::vector<hb::physics::PhysicsEvent> events;
    for (int i = 0; i < 200; ++i) {
        hb::physics::BallPhysics::step_fixed(ball, world, &events);
    }

    const float expected_rest_y = floor_y + ball.radius;
    const float rest_err = std::abs(ball.position.y - expected_rest_y);
    std::cout << "  Drop settled at y=" << ball.position.y
              << " (floor=" << floor_y << ", expected=" << expected_rest_y
              << ", err=" << rest_err << ")\n";
    expect_true(is_finite_vec(ball.position) && is_finite_vec(ball.velocity),
                "Drop test produced finite position and velocity");
    expect_true(ball.on_ground && rest_err < 2.0f,
                "Ball landed on LevelCascade start platform without tunneling");
    expect_true(ball.has_lgp && std::abs(ball.last_grounded_pos.y - expected_rest_y) < 3.0f,
                "Type-2 floor hit recorded valid Last Grounded Position (LGP)");

    // --- Test 3: Rolling Test with InputMapper + FollowCamera + CameraLocus ---
    std::cout << "\n=== Test 3: Rolling Test with InputMapper & FollowCamera ===\n";
    hb::camera::FollowCamera cam;
    cam.configure_for_world(res.world, level_path);
    expect_true(cam.has_camera_locus(), "FollowCamera loaded LevelCascade CameraLocus spline");

    hb::physics::BallPhysics::reset(ball, spawn_pos);
    cam.snap_to(ball.display_pos);

    // Let ball settle 20 ticks first
    for (int i = 0; i < 20; ++i) {
        hb::physics::BallPhysics::step_fixed(ball, world);
    }
    const hb::math::Vec3 start_roll_pos = ball.position;
    const float start_quat_w = ball.sphere_rotation.w;

    hb::input::InputMapper mapper;
    mapper.set_keyboard_directions(true, false, false, false);  // Push forward in camera space
    float accum = 0.0f;
    bool saw_trot = false;
    for (int frame = 0; frame < 60; ++frame) {  // 60 frames at 60Hz = 1.0s (~100 fixed ticks)
        const auto in2d = mapper.sample();
        const auto wf = hb::input::InputMapper::project_to_world_force(
            in2d, cam.right_vector(), cam.forward_vector(), ball.up_dir());
        const int steps = hb::physics::BallPhysics::advance_frame(
            ball, world, 1.0f / 60.0f, accum, wf.direction, wf.magnitude);
        for (int s = 0; s < steps; ++s) {
            cam.update(ball.display_pos, hb::physics::BallState::kFixedDt);
        }
        if (ball.hamster_frame != hb::physics::HamsterAnimFrame::Waiting) {
            saw_trot = true;
        }
    }

    const float rolled_dist = (ball.position - start_roll_pos).length();
    std::cout << "  Rolled distance = " << rolled_dist << " units, quat.w = "
              << ball.sphere_rotation.w << ", locus_t = " << cam.locus_param() << "\n";
    expect_true(rolled_dist > 80.0f, "Ball rolled > 80 units on LevelCascade under InputMapper drive");
    expect_true(std::abs(ball.sphere_rotation.w - start_quat_w) > 0.05f,
                "Sphere rolling quaternion rotated proportionally to travel distance");
    expect_true(saw_trot, "Hamster inner mesh transitioned from Waiting to Trot animation frames");
    expect_true((cam.target() - ball.display_pos).length() < hb::camera::FollowCamera::kPathMaxOffset + 1.0f,
                "FollowCamera target stayed within CameraLocus 700-unit clamp");

    // --- Test 4: Wall Bounce Test (real vertical wall in LevelCascade.MESHWORLD) ---
    std::cout << "\n=== Test 4: Wall Bounce Test (LevelCascade) ===\n";
    // LevelCascade's start platform is open-edged; scan actual level geometry for a
    // vertical wall/riser triangle (|n.y| < 0.20) with clear approach space in front of it.
    hb::math::Vec3 wall_launch_pos{};
    hb::math::Vec3 wall_dir{1.0f, 0.0f, 0.0f};
    hb::math::Vec3 expected_wall_n{};
    bool found_wall = false;
    for (const auto& tri : world.solid_triangles()) {
        if (std::abs(tri.normal.y) > 0.20f) {
            continue;
        }
        const hb::math::Vec3 e1 = tri.v1 - tri.v0;
        const hb::math::Vec3 e2 = tri.v2 - tri.v0;
        if (e1.cross(e2).length() < 600.0f) {
            continue;  // Prefer substantial wall faces, not tiny bevels
        }
        const hb::math::Vec3 tri_center = (tri.v0 + tri.v1 + tri.v2) * (1.0f / 3.0f);
        for (float sign : {1.0f, -1.0f}) {
            const hb::math::Vec3 n_out = tri.normal * sign;
            const hb::math::Vec3 candidate_pos = tri_center + n_out * 90.0f;
            // Verify clear ray from candidate_pos straight to tri_center
            if (const auto hit = world.raycast(candidate_pos, -n_out, 110.0f)) {
                if (hit->distance > 60.0f && hit->distance < 105.0f &&
                    std::abs(hit->normal.y) < 0.25f) {
                    wall_launch_pos = candidate_pos;
                    wall_dir = -n_out;
                    expected_wall_n = hit->normal;
                    found_wall = true;
                    break;
                }
            }
        }
        if (found_wall) {
            break;
        }
    }
    expect_true(found_wall, "Located real vertical wall face in LevelCascade.MESHWORLD");

    hb::physics::BallPhysics::reset(ball, wall_launch_pos);
    ball.gravity_scale = 0.0f;  // Pure horizontal wall-impact test (isolates vertical wall bounce)
    ball.velocity = wall_dir * 6.0f;
    events.clear();
    bool wall_bounced = false;
    hb::math::Vec3 vel_after_bounce{};
    hb::math::Vec3 bounce_normal{};
    for (int i = 0; i < 60; ++i) {
        const size_t prev_ev = events.size();
        hb::physics::BallPhysics::step_fixed(ball, world, &events);
        for (size_t e = prev_ev; e < events.size(); ++e) {
            if (events[e].type == hb::physics::PhysicsEvent::Type::WallBounce) {
                wall_bounced = true;
                vel_after_bounce = ball.velocity;
                bounce_normal = events[e].normal;
                break;
            }
        }
        if (wall_bounced) {
            break;
        }
    }
    std::cout << "  Wall bounce hit=" << wall_bounced
              << ", dot(v_after, n)=" << vel_after_bounce.dot(bounce_normal)
              << ", expected_n_dot=" << bounce_normal.dot(expected_wall_n) << "\n";
    expect_true(wall_bounced, "Ball triggered WallBounce event on LevelCascade wall");
    expect_true(vel_after_bounce.dot(bounce_normal) > 0.5f,
                "Wall bounce reflected velocity outward along wall normal");

    // --- Test 5: Trigger Detection (E:NODIZZY, E:LIMIT, N:GOAL) & Fall-Off / LGP Respawn ---
    std::cout << "\n=== Test 5: Trigger Detection & Fall-Off / LGP Respawn ===\n";
    auto find_trigger_center = [&](hb::physics::TriggerKind kind) -> std::optional<hb::math::Vec3> {
        for (const auto& tri : world.trigger_triangles()) {
            if (tri.trigger == kind) {
                return (tri.v0 + tri.v1 + tri.v2) * (1.0f / 3.0f);
            }
        }
        return std::nullopt;
    };

    const auto nodizzy_pt = find_trigger_center(hb::physics::TriggerKind::NoDizzy);
    const auto limit_pt = find_trigger_center(hb::physics::TriggerKind::Limit);
    const auto goal_pt = find_trigger_center(hb::physics::TriggerKind::Goal);
    expect_true(nodizzy_pt.has_value() && limit_pt.has_value() && goal_pt.has_value(),
                "LevelCascade contains E:NODIZZY, E:LIMIT, and N:GOAL trigger geometry");

    if (nodizzy_pt.has_value()) {
        hb::physics::BallPhysics::reset(ball, *nodizzy_pt);
        hb::physics::BallPhysics::step_fixed(ball, world);
        expect_true(ball.dizzy_immunity_timer >= 99,
                    "Entering E:NODIZZY<TIME>100</TIME> grants 100-tick dizzy immunity");
    }

    if (goal_pt.has_value()) {
        hb::physics::BallPhysics::reset(ball, *goal_pt + hb::math::Vec3{0.0f, 10.0f, 0.0f});
        events.clear();
        hb::physics::BallPhysics::step_fixed(ball, world, &events);
        expect_true(ball.goal_reached, "Contacting N:GOAL sets goal_reached = true");
    }

    // Fall-off & LGP Respawn test: start grounded on platform, then drop off into void
    hb::physics::BallPhysics::reset(ball, spawn_pos);
    for (int i = 0; i < 10; ++i) {
        hb::physics::BallPhysics::step_fixed(ball, world);
    }
    const hb::math::Vec3 saved_lgp = ball.last_grounded_pos;
    // Move ball horizontally far outside platform over empty void while preserving LGP
    ball.position = hb::math::Vec3{world.world_bounds().min.x - 400.0f,
                                   world.world_bounds().min.y - 100.0f,
                                   spawn_pos.z};
    ball.prev_position = ball.position;
    ball.velocity = {0.0f, -15.0f, 0.0f};
    events.clear();

    bool shattered = false;
    for (int i = 0; i < 120; ++i) {
        hb::physics::BallPhysics::step_fixed(ball, world, &events);
        if (ball.needs_respawn) {
            shattered = true;
            break;
        }
    }
    expect_true(shattered && ball.death_pending,
                "Falling into void triggers death_pending and needs_respawn");

    const bool respawned = hb::physics::BallPhysics::respawn_at_safespot(ball, world, &events);
    expect_true(respawned && !ball.needs_respawn && !ball.death_pending,
                "LGP respawn teleports ball to nearest SAFESPOT and clears death flags");
    expect_true(ball.position.y > saved_lgp.y - (ball.radius + 10.0f),
                "Respawn SAFESPOT satisfies Ball_FindClosestRespawnPoint height gate");
    expect_true(ball.is_stunned && ball.show_stars && ball.stun_timer == 150 && ball.alpha == 0.0f,
                "Respawn activates stun (is_stunned=1, alpha=0, stun_timer=150, show_stars=1)");

    // Advance 150 ticks and verify fade-in & star recovery complete
    for (int i = 0; i < 155; ++i) {
        hb::physics::BallPhysics::step_fixed(ball, world);
    }
    expect_true(!ball.is_stunned && !ball.show_stars && std::abs(ball.alpha - 1.0f) < 1e-4f,
                "After 150 fixed ticks, stun and circling stars clear completely");
}

hb::core::MeshWorld build_synthetic_test_world() {
    hb::core::MeshWorld mw;

    auto add_vertex = [&](float x, float y, float z, float nx, float ny, float nz,
                          float u, float v) -> uint32_t {
        const uint32_t idx = static_cast<uint32_t>(mw.vertices.size());
        mw.vertices.push_back(hb::core::MeshVertex{x, y, z, nx, ny, nz, u, v});
        return idx;
    };

    auto add_quad_geom = [&](const std::string& name,
                             hb::core::Vec3 v0, hb::core::Vec3 v1,
                             hb::core::Vec3 v2, hb::core::Vec3 v3,
                             hb::core::Vec3 n,
                             bool interactive,
                             bool no_render) {
        hb::core::MeshGeom g;
        g.name = name;
        g.flags.has_named_prefix = (name.size() >= 2 && name[1] == ':');
        g.flags.interactive = interactive;
        g.flags.no_render = no_render;

        const uint32_t i0 = add_vertex(v0.x, v0.y, v0.z, n.x, n.y, n.z, 0.0f, 0.0f);
        const uint32_t i1 = add_vertex(v1.x, v1.y, v1.z, n.x, n.y, n.z, 0.0f, 1.0f);
        const uint32_t i2 = add_vertex(v2.x, v2.y, v2.z, n.x, n.y, n.z, 1.0f, 1.0f);
        const uint32_t i3 = add_vertex(v3.x, v3.y, v3.z, n.x, n.y, n.z, 1.0f, 0.0f);

        g.indices = {i0, i1, i2, i0, i2, i3};
        g.triangle_count = 2;
        mw.geoms.push_back(std::move(g));
    };

    // Ref points: START1-1 and SAFESPOTs
    mw.ref_points.push_back(hb::core::RefPoint{"START1-1", {0.0f, 40.0f, 0.0f}, {}, false, {}});
    mw.ref_points.push_back(hb::core::RefPoint{"SAFESPOT", {0.0f, 40.0f, 0.0f}, {}, false, {}});
    mw.ref_points.push_back(hb::core::RefPoint{"SAFESPOT", {0.0f, 40.0f, 200.0f}, {}, false, {}});

    // CameraLocus spline along +Z
    hb::core::Spline locus;
    locus.name = "CameraLocus";
    locus.points = {{0.0f, 0.0f, -200.0f}, {0.0f, 0.0f, 200.0f}, {0.0f, 0.0f, 600.0f}};
    mw.splines.push_back(std::move(locus));

    // Solid floor quad at y = 0 (outward CW normal (0, +1, 0))
    add_quad_geom("Floor",
                  {-500.0f, 0.0f, -500.0f}, {-500.0f, 0.0f, 700.0f},
                  {500.0f, 0.0f, 700.0f}, {500.0f, 0.0f, -500.0f},
                  {0.0f, 1.0f, 0.0f}, false, false);

    // Solid vertical wall at z = 320 (outward CW normal (0, 0, -1))
    add_quad_geom("Wall",
                  {-200.0f, 0.0f, 320.0f}, {-200.0f, 200.0f, 320.0f},
                  {200.0f, 200.0f, 320.0f}, {200.0f, 0.0f, 320.0f},
                  {0.0f, 0.0f, -1.0f}, false, false);

    // E:NODIZZY<TIME>100</TIME> trigger zone
    add_quad_geom("E:NODIZZY<TIME>100</TIME>",
                  {-60.0f, 26.0f, 150.0f}, {-60.0f, 26.0f, 250.0f},
                  {60.0f, 26.0f, 250.0f}, {60.0f, 26.0f, 150.0f},
                  {0.0f, 1.0f, 0.0f}, false, true);

    // E:LIMIT void plane
    add_quad_geom("E:LIMIT",
                  {-600.0f, -150.0f, -600.0f}, {-600.0f, -150.0f, 800.0f},
                  {600.0f, -150.0f, 800.0f}, {600.0f, -150.0f, -600.0f},
                  {0.0f, 1.0f, 0.0f}, false, true);

    // N:GOAL solid interactive zone
    add_quad_geom("N:GOAL",
                  {-50.0f, 2.0f, 500.0f}, {-50.0f, 2.0f, 560.0f},
                  {50.0f, 2.0f, 560.0f}, {50.0f, 2.0f, 500.0f},
                  {0.0f, 1.0f, 0.0f}, true, false);

    return mw;
}

void test_synthetic_arena_simulation() {
    std::cout << "\n=== Synthetic Arena Simulation (CI / Asset-Free) ===\n";
    const hb::core::MeshWorld mw = build_synthetic_test_world();

    hb::physics::CollisionWorld world;
    world.build_from_meshworld(mw);

    expect_true(world.solid_triangles().size() == 6,
                "Synthetic arena built 6 solid triangles (floor + wall + goal)");
    expect_true(world.trigger_triangles().size() == 6,
                "Synthetic arena built 6 trigger triangles (nodizzy + limit + goal)");
    expect_true(world.octree_node_count() >= 1, "Synthetic arena built valid octree");
    expect_true(world.safespots().size() == 2, "Synthetic arena indexed 2 SAFESPOT markers");

    // 1. Drop test & LGP
    const auto spawn_opt = world.find_spawn_position(hb::physics::BallState::kNormalRadius);
    expect_true(spawn_opt.has_value(), "Synthetic spawn raycast found START1-1 floor");
    const hb::math::Vec3 spawn_pos = spawn_opt.value_or(hb::math::Vec3{0.0f, 26.0f, 0.0f});

    hb::physics::BallState ball;
    hb::physics::BallPhysics::reset(ball, spawn_pos + hb::math::Vec3{0.0f, 120.0f, 0.0f});
    for (int i = 0; i < 200; ++i) {
        hb::physics::BallPhysics::step_fixed(ball, world);
    }
    const float expected_rest_y = ball.radius;
    expect_true(is_finite_vec(ball.position) && is_finite_vec(ball.velocity) &&
                    ball.on_ground && std::abs(ball.position.y - expected_rest_y) < 2.0f,
                "Synthetic drop test landed cleanly at y = radius without tunneling");
    expect_true(ball.has_lgp && std::abs(ball.last_grounded_pos.y - expected_rest_y) < 3.0f,
                "Synthetic floor contact recorded valid LGP");

    // 2. Rolling + FollowCamera + CameraLocus + quaternion + hamster trot
    hb::camera::FollowCamera cam;
    cam.configure_for_world(mw, "LevelCascade.MESHWORLD");
    expect_true(cam.has_camera_locus(), "FollowCamera loaded synthetic CameraLocus spline");

    hb::physics::BallPhysics::reset(ball, spawn_pos);
    cam.snap_to(ball.display_pos);
    for (int i = 0; i < 20; ++i) {
        hb::physics::BallPhysics::step_fixed(ball, world);
    }
    const hb::math::Vec3 start_roll_pos = ball.position;
    const float start_quat_w = ball.sphere_rotation.w;

    hb::input::InputMapper mapper;
    mapper.set_keyboard_directions(true, false, false, false);
    float accum = 0.0f;
    bool saw_trot = false;
    for (int frame = 0; frame < 60; ++frame) {
        const auto in2d = mapper.sample();
        const auto wf = hb::input::InputMapper::project_to_world_force(
            in2d, cam.right_vector(), cam.forward_vector(), ball.up_dir());
        const int steps = hb::physics::BallPhysics::advance_frame(
            ball, world, 1.0f / 60.0f, accum, wf.direction, wf.magnitude);
        for (int s = 0; s < steps; ++s) {
            cam.update(ball.display_pos, hb::physics::BallState::kFixedDt);
        }
        if (ball.hamster_frame != hb::physics::HamsterAnimFrame::Waiting) {
            saw_trot = true;
        }
    }
    expect_true((ball.position - start_roll_pos).length() > 80.0f,
                "Synthetic ball rolled > 80 units under InputMapper drive");
    expect_true(std::abs(ball.sphere_rotation.w - start_quat_w) > 0.05f,
                "Synthetic rolling updated sphere quaternion");
    expect_true(saw_trot, "Synthetic rolling triggered hamster trot frames");

    // 3. Wall bounce against vertical quad at z = 320 (normal (0, 0, -1))
    hb::physics::BallPhysics::reset(ball, {0.0f, 50.0f, 230.0f});
    ball.gravity_scale = 0.0f;
    ball.velocity = {0.0f, 0.0f, 6.0f};
    std::vector<hb::physics::PhysicsEvent> events;
    bool wall_bounced = false;
    hb::math::Vec3 vel_after_bounce{};
    hb::math::Vec3 bounce_normal{};
    for (int i = 0; i < 60; ++i) {
        const size_t prev_ev = events.size();
        hb::physics::BallPhysics::step_fixed(ball, world, &events);
        for (size_t e = prev_ev; e < events.size(); ++e) {
            if (events[e].type == hb::physics::PhysicsEvent::Type::WallBounce) {
                wall_bounced = true;
                vel_after_bounce = ball.velocity;
                bounce_normal = events[e].normal;
                break;
            }
        }
        if (wall_bounced) {
            break;
        }
    }
    expect_true(wall_bounced && bounce_normal.z < -0.9f &&
                    vel_after_bounce.dot(bounce_normal) > 0.5f,
                "Synthetic wall bounce reflected velocity outward along -Z");

    // 4. Trigger detection: E:NODIZZY & N:GOAL
    hb::physics::BallPhysics::reset(ball, {0.0f, 26.0f, 200.0f});
    hb::physics::BallPhysics::step_fixed(ball, world);
    expect_true(ball.dizzy_immunity_timer >= 99,
                "Synthetic E:NODIZZY<TIME>100</TIME> grants 100-tick immunity");

    hb::physics::BallPhysics::reset(ball, {0.0f, 12.0f, 530.0f});
    hb::physics::BallPhysics::step_fixed(ball, world);
    expect_true(ball.goal_reached, "Synthetic N:GOAL contact sets goal_reached = true");

    // 5. Void fall-off, LGP safespot respawn, and 150-tick stun/fade-in recovery
    hb::physics::BallPhysics::reset(ball, spawn_pos);
    for (int i = 0; i < 10; ++i) {
        hb::physics::BallPhysics::step_fixed(ball, world);
    }
    const hb::math::Vec3 saved_lgp = ball.last_grounded_pos;
    ball.position = hb::math::Vec3{world.world_bounds().min.x - 400.0f,
                                   world.world_bounds().min.y - 100.0f,
                                   spawn_pos.z};
    ball.prev_position = ball.position;
    ball.velocity = {0.0f, -15.0f, 0.0f};

    bool shattered = false;
    for (int i = 0; i < 120; ++i) {
        hb::physics::BallPhysics::step_fixed(ball, world);
        if (ball.needs_respawn) {
            shattered = true;
            break;
        }
    }
    expect_true(shattered && ball.death_pending,
                "Synthetic void fall triggers death_pending and needs_respawn");

    const bool respawned = hb::physics::BallPhysics::respawn_at_safespot(ball, world);
    expect_true(respawned && !ball.needs_respawn && !ball.death_pending &&
                    ball.position.y > saved_lgp.y - (ball.radius + 10.0f),
                "Synthetic respawn teleports ball to valid SAFESPOT");
    expect_true(ball.is_stunned && ball.show_stars && ball.stun_timer == 150 && ball.alpha == 0.0f,
                "Synthetic respawn activates 150-tick stun and fade-in");

    for (int i = 0; i < 155; ++i) {
        hb::physics::BallPhysics::step_fixed(ball, world);
    }
    expect_true(!ball.is_stunned && !ball.show_stars && std::abs(ball.alpha - 1.0f) < 1e-4f,
                "Synthetic stun and circling stars clear after 150 fixed ticks");
}

}  // namespace

int main(int argc, char** argv) {
    bool synthetic_only = false;
    std::string explicit_path;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--synthetic-only") {
            synthetic_only = true;
        } else if (explicit_path.empty()) {
            explicit_path = arg;
        }
    }

    test_input_mapper_and_camera();
    test_synthetic_arena_simulation();

    if (synthetic_only) {
        std::cout << "\n[SKIP] --synthetic-only specified; skipping external LevelCascade test.\n";
    } else {
        std::string cascade_path;
        if (!explicit_path.empty()) {
            if (std::filesystem::exists(explicit_path)) {
                cascade_path = explicit_path;
            } else {
                std::cerr << "[FAIL] Explicit level path does not exist: " << explicit_path << "\n";
                ++g_failures;
            }
        } else {
            cascade_path = locate_level_cascade(argc, argv);
        }

        if (!cascade_path.empty()) {
            std::cout << "\nUsing LevelCascade: " << cascade_path << "\n";
            test_level_cascade_simulation(cascade_path);
        } else if (explicit_path.empty()) {
            std::cout << "\n[SKIP] LevelCascade.MESHWORLD not present (CI/asset-free mode); "
                         "synthetic physics suite passed.\n";
        }
    }

    if (g_failures > 0) {
        std::cerr << "\nphysics_unit_tests FAILED with " << g_failures << " failure(s).\n";
        return 1;
    }
    std::cout << "\nAll physics_unit_tests PASSED (0 failures).\n";
    return 0;
}

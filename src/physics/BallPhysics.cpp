#include "physics/BallPhysics.hpp"

#include <algorithm>
#include <cmath>

namespace hb::physics {

namespace {

float wrap_angle_pi(float a) {
    while (a > hb::math::kPi) {
        a -= 2.0f * hb::math::kPi;
    }
    while (a < -hb::math::kPi) {
        a += 2.0f * hb::math::kPi;
    }
    return a;
}

float compute_facing_yaw(GravityPlane plane, const hb::math::Vec3& v) {
    switch (plane) {
        case GravityPlane::StandardY:
            return std::atan2(v.x, v.z);
        case GravityPlane::TiltedX:
            return std::atan2(-v.y, v.z);
        case GravityPlane::PlaneZ:
            return std::atan2(v.x, v.y);
    }
    return std::atan2(v.x, v.z);
}

hb::math::Quat quat_align_y_to_up(const hb::math::Vec3& up) {
    const hb::math::Vec3 default_up{0.0f, 1.0f, 0.0f};
    const float d = std::clamp(default_up.dot(up), -1.0f, 1.0f);
    if (d > 0.9999f) {
        return hb::math::Quat::identity();
    }
    if (d < -0.9999f) {
        return hb::math::Quat::from_axis_angle({1.0f, 0.0f, 0.0f}, hb::math::kPi);
    }
    const hb::math::Vec3 axis = default_up.cross(up).normalized();
    return hb::math::Quat::from_axis_angle(axis, std::acos(d));
}

}  // namespace

hb::math::Vec3 BallState::gravity_dir() const {
    switch (gravity_plane) {
        case GravityPlane::StandardY:
            return {0.0f, -1.0f, 0.0f};
        case GravityPlane::TiltedX:
            return {-1.0f, 0.0f, 0.0f};
        case GravityPlane::PlaneZ:
            return {0.0f, 0.0f, 1.0f};
    }
    return {0.0f, -1.0f, 0.0f};
}

hb::math::Mat4 BallState::sphere_model_matrix(float interp_alpha) const {
    const hb::math::Vec3 pos = interpolated_position(interp_alpha);
    return hb::math::Mat4::translate(pos) *
           hb::math::Mat4::from_quat(sphere_rotation) *
           hb::math::Mat4::scale(mesh_scale());
}

hb::math::Mat4 BallState::hamster_model_matrix(float interp_alpha) const {
    const hb::math::Vec3 pos = interpolated_position(interp_alpha);
    const hb::math::Mat4 align_up = hb::math::Mat4::from_quat(quat_align_y_to_up(up_dir()));
    return hb::math::Mat4::translate(pos) *
           align_up *
           hb::math::Mat4::rotate_y(hamster_yaw) *
           hb::math::Mat4::rotate_x(hamster_pitch) *
           hb::math::Mat4::scale(mesh_scale());
}

void BallPhysics::reset(BallState& ball, const hb::math::Vec3& spawn_pos) {
    const int32_t saved_dizzy = ball.dizzy_total_count;
    const int32_t saved_broken = ball.broken_total_count;
    ball = BallState{};
    ball.dizzy_total_count = saved_dizzy;
    ball.broken_total_count = saved_broken;
    ball.position = spawn_pos;
    ball.prev_position = spawn_pos;
    ball.last_grounded_pos = spawn_pos;
    ball.has_lgp = true;
    ball.display_pos = spawn_pos;
    ball.cam_follow_factor = 1.0f;
    ball.cam_snap_flag = true;
}

void BallPhysics::apply_force_v2(BallState& ball,
                                 const hb::math::Vec3& dir,
                                 float magnitude) {
    // Verified guard conditions (Ball_ApplyForceV2 0x004016F0, SPEC_M2.md §1.5)
    if (ball.is_stunned || ball.in_tarpit || ball.no_control_timer > 0 ||
        ball.impact_count >= 81) {
        return;
    }

    float mult = magnitude;
    if (ball.impact_count != 0) {
        mult *= 0.25f;  // _DAT_004CF380: quarter control while recovering from impact/dizzy
    }
    if (ball.in_tube) {
        mult *= 0.0f;   // _DAT_004CF378: zero force in tube / respawn sequence
    }
    if (ball.on_ice) {
        mult *= 0.20f;  // _DAT_004CF374: slippery ice traction
    }
    if (ball.is_shrunk) {
        mult *= 0.75f;  // _DAT_004CF36C: shrunk force reduction
    }

    ball.force_accum += dir * (mult * ball.speed_scale);

    if (dir.length_sq() > 1e-8f) {
        ball.hamster_target_yaw = compute_facing_yaw(ball.gravity_plane, dir);
        ball.hamster_yaw_forced = true;
    }
}

void BallPhysics::grant_dizzy_immunity(BallState& ball, int32_t frames) {
    ball.bounce_count = 0;
    ball.dizzy_immunity_timer = std::max(ball.dizzy_immunity_timer, frames);
}

void BallPhysics::shrink(BallState& ball) {
    ball.is_shrunk = true;
    ball.radius = BallState::kShrunkRadius;
    ball.max_speed = BallState::kShrunkMaxSpeed;
}

void BallPhysics::grow(BallState& ball) {
    ball.is_shrunk = false;
    ball.radius = BallState::kNormalRadius;
    ball.max_speed = BallState::kDefaultMaxSpeed;
}

void BallPhysics::apply_dizzy_trajectory(BallState& ball,
                                         std::vector<PhysicsEvent>* out_events) {
    // Ball_ApplyTrajectory (0x00403750, SPEC_M2.md §1.7)
    ball.velocity *= 0.5f;
    ball.velocity.y *= 1.25f;
    ball.impact_count = 100;
    ball.death_pending = true;
    ball.bounce_count = 0;
    ++ball.dizzy_total_count;

    if (out_events != nullptr) {
        out_events->push_back(PhysicsEvent{
            PhysicsEvent::Type::DizzyTriggered,
            TriggerKind::None,
            "Dizzy trajectory triggered",
            ball.position,
            ball.ground_normal,
            ball.velocity.length(),
        });
    }
}

void BallPhysics::trigger_shatter(BallState& ball,
                                  const char* reason,
                                  std::vector<PhysicsEvent>* out_events) {
    if (ball.needs_respawn) {
        return;
    }
    ball.needs_respawn = true;
    ball.in_tube = true;  // Shattered/respawn state blocks input
    ++ball.broken_total_count;

    if (out_events != nullptr) {
        out_events->push_back(PhysicsEvent{
            PhysicsEvent::Type::Shattered,
            TriggerKind::None,
            reason ? reason : "Shattered",
            ball.position,
            ball.ground_normal,
            ball.velocity.length(),
        });
    }
}

bool BallPhysics::respawn_at_safespot(BallState& ball,
                                      const CollisionWorld& world,
                                      std::vector<PhysicsEvent>* out_events) {
    const hb::math::Vec3 query_pos = ball.has_lgp ? ball.last_grounded_pos : ball.position;
    auto spot = world.find_closest_safespot(query_pos, ball.radius);
    if (!spot.has_value()) {
        spot = world.find_spawn_position(ball.radius, ball.gravity_dir());
    }
    if (!spot.has_value()) {
        return false;
    }

    // Ball_FindClosestRespawnPoint (0x00405190, SPEC_M2.md §1.7)
    ball.position = *spot;
    ball.prev_position = *spot;
    ball.last_grounded_pos = *spot;
    ball.has_lgp = true;
    ball.velocity = {};
    ball.force_accum = {};
    ball.on_ground = true;
    ball.in_tarpit = false;
    ball.in_tube = false;
    ball.in_water = false;
    ball.water_timer = 0;
    ball.death_pending = false;
    ball.needs_respawn = false;
    ball.bounce_count = 0;
    ball.impact_count = 0;
    ball.no_control_timer = 0;
    ball.airborne_ticks = 0;
    ball.fall_distance = 0.0f;

    // Respawn stun state: 100 ticks fade-in (1.0s), 150 ticks stars (1.5s)
    ball.is_stunned = true;
    ball.show_stars = true;
    ball.alpha = 0.0f;
    ball.stun_timer = 150;

    // Snap camera immediately on respawn
    ball.display_pos = *spot;
    ball.cam_follow_factor = 1.0f;
    ball.cam_snap_flag = true;

    if (out_events != nullptr) {
        out_events->push_back(PhysicsEvent{
            PhysicsEvent::Type::Respawned,
            TriggerKind::None,
            "Respawned at closest SAFESPOT via LGP",
            ball.position,
            ball.up_dir(),
            0.0f,
        });
    }
    return true;
}

void BallPhysics::process_triggers(BallState& ball,
                                   const CollisionWorld& world,
                                   std::vector<PhysicsEvent>* out_events) {
    const auto overlaps = world.query_triggers(ball.position, ball.radius);
    for (const auto& ov : overlaps) {
        if (out_events != nullptr) {
            out_events->push_back(PhysicsEvent{
                PhysicsEvent::Type::TriggerEntered,
                ov.kind,
                ov.geom_name,
                ov.contact_point,
                ov.normal,
                ball.velocity.length(),
            });
        }

        switch (ov.kind) {
            case TriggerKind::Goal:
                if (!ball.in_tarpit && !ball.goal_reached) {
                    ball.goal_reached = true;
                    if (out_events != nullptr) {
                        out_events->push_back(PhysicsEvent{
                            PhysicsEvent::Type::GoalReached,
                            ov.kind,
                            ov.geom_name,
                            ov.contact_point,
                            ov.normal,
                            ball.velocity.length(),
                        });
                    }
                }
                break;

            case TriggerKind::Water:
                ball.in_water = true;
                ball.water_timer = 10;
                break;

            case TriggerKind::Tarpit:
                ball.in_tarpit = true;
                ball.on_ground = false;
                ball.velocity = {};
                break;

            case TriggerKind::NoControl:
                ball.no_control_timer = std::max(ball.no_control_timer, 10);
                break;

            case TriggerKind::Ice:
                ball.on_ice = true;
                break;

            case TriggerKind::Bumper: {
                // Deflect ball away from bumper normal with crisp impulse.
                const hb::math::Vec3 push = ov.normal.normalized(ball.up_dir());
                ball.velocity += push * 4.0f;
                break;
            }

            case TriggerKind::Limit:
                ball.death_pending = true;
                break;

            case TriggerKind::NoDizzy:
                grant_dizzy_immunity(ball, ov.param_time > 0 ? ov.param_time : 100);
                break;

            case TriggerKind::Jump:
                if (ball.jump_cooldown <= 0) {
                    ball.velocity += ball.up_dir() * 6.0f;
                    ball.jump_cooldown = 10;
                    ball.no_control_timer = std::max(ball.no_control_timer, 10);
                }
                break;

            case TriggerKind::Shrink:
                if (!ball.is_shrunk) {
                    shrink(ball);
                }
                break;

            case TriggerKind::Grow:
                if (ball.is_shrunk) {
                    grow(ball);
                }
                break;

            case TriggerKind::Swallow:
                trigger_shatter(ball, "E:SWALLOW", out_events);
                break;

            case TriggerKind::Trajectory:
                if (ov.param_vec.length_sq() > 1e-6f) {
                    ball.velocity = ov.param_vec;
                }
                break;

            case TriggerKind::Break:
                trigger_shatter(ball, "E:BREAK", out_events);
                break;

            default:
                break;
        }
    }
}

void BallPhysics::update_visual_transforms(BallState& ball, const hb::math::Vec3& displacement) {
    const hb::math::Vec3 up = ball.up_dir();

    // 1. Sphere rolling quaternion (SPEC_M2.md §5.2): no-slip Δθ = |Δp_tan| / radius
    const hb::math::Vec3 dp_tan = displacement - up * displacement.dot(up);
    const float tan_dist = dp_tan.length();
    if (tan_dist > 1e-5f && ball.radius > 1e-3f) {
        const hb::math::Vec3 roll_axis = up.cross(dp_tan).normalized();
        if (roll_axis.length_sq() > 0.5f) {
            const float dtheta = tan_dist / ball.radius;
            const hb::math::Quat q_delta = hb::math::Quat::from_axis_angle(roll_axis, dtheta);
            ball.sphere_rotation = (q_delta * ball.sphere_rotation).normalized();
        }
    }

    // 2. Hamster trot frame-swap animation (Ball_Update L455-474, SPEC_M2.md §5.3)
    const float disp_len = displacement.length();
    const float raw_inc = disp_len * 0.2f;  // _DAT_004CF374
    constexpr float kIdleThreshold = 0.015f;
    if (raw_inc < kIdleThreshold) {
        ball.hamster_frame = HamsterAnimFrame::Waiting;
    } else {
        const float clamped_inc = std::min(raw_inc, 0.2f);
        ball.hamster_anim_phase += clamped_inc;
        if (ball.hamster_anim_phase >= 3.0f) {
            ball.hamster_anim_phase -= 3.0f;
        }
        const int idx = static_cast<int>(ball.hamster_anim_phase) % 3;
        ball.hamster_frame = static_cast<HamsterAnimFrame>(1 + idx);
    }

    // 3. Hamster smooth facing yaw (Ball_Update L936-968)
    if (tan_dist > 0.05f && !ball.hamster_yaw_forced) {
        ball.hamster_target_yaw = compute_facing_yaw(ball.gravity_plane, dp_tan);
    }
    const float diff = wrap_angle_pi(ball.hamster_target_yaw - ball.hamster_yaw);
    const float max_turn = ball.hamster_yaw_forced ? 0.26f : 0.08f;
    ball.hamster_yaw = wrap_angle_pi(ball.hamster_yaw + std::clamp(diff, -max_turn, max_turn));
    ball.hamster_yaw_forced = false;

    // 4. Hamster centrifuge / climb pitch inside the ball (Ball_Update L972-1041)
    const float speed = ball.velocity.length();
    const float high_speed_thresh = ball.max_speed * 0.85f;
    if (speed > high_speed_thresh) {
        ball.hamster_spin_speed = std::min(speed * 0.06f, 0.35f);
        ball.hamster_pitch = wrap_angle_pi(ball.hamster_pitch + ball.hamster_spin_speed);
    } else {
        ball.hamster_spin_speed *= 0.90f;
        // Gently settle back to upright (0 rad)
        ball.hamster_pitch *= 0.88f;
        if (std::abs(ball.hamster_pitch) < 1e-3f) {
            ball.hamster_pitch = 0.0f;
        }
    }

    // 5. Camera smooth target display_pos (Ball_Update L1042-1074)
    ball.display_pos += (ball.position - ball.display_pos) * ball.cam_follow_factor;
    if (!ball.on_ground) {
        ball.cam_follow_factor *= 0.85f;  // _DAT_004CF4C0
    } else {
        ball.cam_follow_factor = std::max(ball.cam_follow_factor, 0.01f);
        ball.cam_follow_factor = std::min(1.0f, ball.cam_follow_factor * 1.05f);
    }
    if (ball.cam_snap_flag) {
        ball.display_pos = ball.position;
        ball.cam_snap_flag = false;
    }
}

void BallPhysics::step_fixed(BallState& ball,
                             const CollisionWorld& world,
                             std::vector<PhysicsEvent>* out_events) {
    ++ball.tick_count;
    constexpr float dt = BallState::kFixedDt;
    const hb::math::Vec3 g_dir = ball.gravity_dir();
    const hb::math::Vec3 up = -g_dir;

    // --- Phase 1: Timer decay & respawn stun recovery ---
    if (ball.impact_count > 0) {
        --ball.impact_count;
    }
    if (ball.dizzy_immunity_timer > 0) {
        --ball.dizzy_immunity_timer;
    }
    if (ball.no_control_timer > 0) {
        --ball.no_control_timer;
    }
    if (ball.jump_cooldown > 0) {
        --ball.jump_cooldown;
    }
    if (ball.water_timer > 0) {
        --ball.water_timer;
        if (ball.water_timer == 0) {
            ball.in_water = false;
        }
    }
    ball.on_ice = false;  // Re-asserted each tick by N:ICE contact

    if (ball.is_stunned) {
        ball.alpha += 0.01f;  // _DAT_004CF524 (100 ticks = 1.0s at 100 Hz)
        if (ball.alpha >= 1.0f) {
            ball.alpha = 1.0f;
            ball.is_stunned = false;
        }
    }
    if (ball.stun_timer > 0) {
        --ball.stun_timer;
        if (ball.stun_timer == 0) {
            ball.show_stars = false;
        }
    }

    // Sweat flashing ToggleTimer (period = 20 ticks, SPEC_M2.md §5.3)
    if (++ball.sweat_flash_counter >= 20) {
        ball.sweat_flash_counter = 0;
        ball.sweat_flash_active = !ball.sweat_flash_active;
    }

    // --- Phase 2: Consume ephemeral force accumulator & save prev_position ---
    const hb::math::Vec3 input_vel = ball.force_accum;
    ball.force_accum = {};
    ball.prev_position = ball.position;

    // Frozen states (tarpit / respawn stun) lock position cleanly.
    if (ball.in_tarpit || ball.is_stunned) {
        ball.velocity = {};
        update_visual_transforms(ball, {});
        return;
    }

    // --- Phase 3: Add input velocity & clamp (Ball_AdvancePositionOrCollision Phase 2) ---
    if (input_vel.length_sq() > 0.0f) {
        const float old_speed = ball.velocity.length();
        // Horizontal driving speed soft-cap respects ball.max_speed (and 0.25x if shrunk)
        const float effective_max = ball.is_shrunk ? (ball.max_speed * 0.25f) : ball.max_speed;
        const hb::math::Vec3 horiz_before = ball.velocity - up * ball.velocity.dot(up);
        const hb::math::Vec3 horiz_input = input_vel - up * input_vel.dot(up);
        const hb::math::Vec3 horiz_after = horiz_before + horiz_input;
        const float horiz_speed = horiz_after.length();

        if (horiz_speed > effective_max && horiz_speed > horiz_before.length()) {
            const float cap = std::max(horiz_before.length(), effective_max);
            const hb::math::Vec3 clamped_horiz = horiz_after * (cap / horiz_speed);
            ball.velocity = clamped_horiz + up * (ball.velocity.dot(up) + input_vel.dot(up));
        } else {
            ball.velocity += input_vel;
        }

        // Hard limit cap (CollisionMesh+0xC70 = 1000.0)
        const float new_speed = ball.velocity.length();
        if (new_speed > BallState::kHardSpeedLimit) {
            const float cap = std::max(old_speed, BallState::kHardSpeedLimit);
            ball.velocity = ball.velocity * (cap / new_speed);
        }
    }

    // --- Phase 4: Damping (Ball_AdvancePositionOrCollision Phase 3) ---
    // damping = (1 - dt) + (1 - friction_damping) * dt = 0.99445f at dt=0.01, friction=0.555
    const float damping = (1.0f - dt) + (1.0f - ball.friction_damping) * dt;
    ball.velocity *= damping;

    // --- Phase 5: Apply gravity before swept move ---
    ball.velocity += g_dir * (BallState::kGravityPerTick * ball.gravity_scale);

    // --- Phase 6: Multi-iteration swept-sphere slide-and-collide (up to 3 iterations) ---
    hb::math::Vec3 pos = ball.position;
    hb::math::Vec3 remaining = ball.velocity;
    bool hit_any = false;
    bool hit_ground = false;
    hb::math::Vec3 best_ground_normal = up;
    float max_impact_normal_speed = 0.0f;

    constexpr float kSkinEps = 0.02f;

    for (int iter = 0; iter < BallState::kMaxSlideIterations; ++iter) {
        const SweepHit hit = world.sweep_sphere(pos, remaining, ball.radius);
        if (!hit.hit) {
            pos += remaining;
            break;
        }

        hit_any = true;
        const hb::math::Vec3 n = hit.normal.normalized(up);

        // Depenetrate or advance up to contact point with tiny skin epsilon
        if (hit.penetration > 0.0f) {
            pos += n * (hit.penetration + kSkinEps);
        } else {
            const float safe_toi = std::max(0.0f, hit.toi - 1e-4f);
            pos += remaining * safe_toi;
            pos += n * kSkinEps;
        }

        // Measure inward impact speed along contact normal
        const float vn = ball.velocity.dot(n);
        const float impact_speed = (vn < 0.0f) ? -vn : 0.0f;
        max_impact_normal_speed = std::max(max_impact_normal_speed, impact_speed);

        const float up_align = n.dot(up);
        const bool is_floor_like = up_align > 0.45f;
        const bool is_steep_slope = (up_align >= 0.05f && up_align <= 0.80f);

        if (is_floor_like) {
            hit_ground = true;
            best_ground_normal = n;
        }

        // Pass 1: Type-2 hit updates Last Grounded Position (LGP, Ball+0x2DC..0x2E4)
        if (is_floor_like && !ball.in_tarpit) {
            ball.last_grounded_pos = pos;
            ball.has_lgp = true;
        }

        // Emit collision event
        if (out_events != nullptr && impact_speed > 0.25f) {
            out_events->push_back(PhysicsEvent{
                is_floor_like ? PhysicsEvent::Type::FloorContact : PhysicsEvent::Type::WallBounce,
                hit.trigger,
                world.geom_name(hit.geom_index),
                hit.contact_point,
                n,
                impact_speed,
            });
        }

        // Reflect / slide velocity along surface normal
        if (vn < 0.0f) {
            const float restitution = is_floor_like
                ? (impact_speed > 1.2f ? BallState::kFloorRestitution : 0.0f)
                : (impact_speed > 0.35f ? BallState::kWallRestitution : 0.0f);
            ball.velocity -= n * ((1.0f + restitution) * vn);
        }

        // Two-regime slope climbing (Sweat Mode, SPEC_M2.md §1.4 & SWEAT_MODE.md)
        if (is_steep_slope && input_vel.length_sq() > 1e-6f && ball.velocity.length() < 1.25f) {
            ball.sweat_flag = true;
            // Gentle grip boost up the slope without launching off the wall
            const hb::math::Vec3 slope_input = input_vel - n * input_vel.dot(n);
            if (slope_input.length_sq() > 1e-8f) {
                const float grip = ball.is_shrunk ? 0.0625f : 0.25f;
                ball.velocity += slope_input.normalized() * (grip * 0.25f);
            }
        } else if (ball.velocity.length() >= ball.max_speed * 0.95f) {
            ball.sweat_flag = false;
        }

        // Project remaining displacement onto sliding plane for next iteration
        const float remaining_frac = std::max(0.0f, 1.0f - hit.toi);
        const hb::math::Vec3 rem_vec = remaining * remaining_frac;
        const float rem_vn = rem_vec.dot(n);
        remaining = (rem_vn < 0.0f) ? (rem_vec - n * rem_vn) : rem_vec;

        // Collision-resolved break condition: dot(vel, gravity_dir) >= -0.01 (_DAT_004CF4E0)
        if (remaining.length_sq() <= 1e-6f) {
            break;
        }
    }

    // --- Phase 7: Commit position & derive post-collision displacement ---
    ball.position = pos;
    const hb::math::Vec3 displacement = ball.position - ball.prev_position;
    const float impact_fall_distance = ball.fall_distance;
    ball.on_ground = hit_ground;
    if (hit_ground) {
        ball.ground_normal = best_ground_normal;
        ball.airborne_ticks = 0;
        ball.fall_distance = 0.0f;
    } else {
        ++ball.airborne_ticks;
        const float fall_step = displacement.dot(g_dir);
        if (fall_step > 0.0f) {
            ball.fall_distance += fall_step;
        }
    }

    // --- Phase 8: Dizzy & Fall-Off / Shatter state machine (SPEC_M2.md §1.7) ---
    // Pass 1 check: if previous frame armed bounce_count > 1 and not death_pending -> Dizzy
    if (hit_any && ball.bounce_count > 1 && !ball.death_pending) {
        apply_dizzy_trajectory(ball, out_events);
    }

    // Pass 2 check: hard impact arms bounce_count (0 -> 1 -> 2) or death_pending (> 1.0 scaled)
    if (hit_any && !ball.is_shrunk && ball.dizzy_immunity_timer == 0) {
        // Scaled impact threshold (matching medium bounce vs extreme fall impact)
        const float normalized_impact = max_impact_normal_speed / 12.0f;
        if (normalized_impact > 1.0f && impact_fall_distance > ball.radius * 8.0f) {
            ball.death_pending = true;
        } else if (normalized_impact >= 0.45f && impact_fall_distance > ball.radius * 3.0f) {
            if (ball.bounce_count == 0) {
                ++ball.bounce_count;
            }
            if (ball.bounce_count != 0 && normalized_impact >= 0.55f) {
                ++ball.bounce_count;
            }
        }
    }

    // Fall-off detection: falling far below world bounds or stopped after death_pending
    if (!world.solid_triangles().empty()) {
        const float void_y = world.world_bounds().min.y - 250.0f;
        if (ball.position.y < void_y) {
            ball.death_pending = true;
            trigger_shatter(ball, "Fell below world bounds", out_events);
        }
    }

    if (ball.death_pending && !ball.needs_respawn) {
        const float primary_delta = std::abs(displacement.dot(g_dir));
        if (hit_ground && primary_delta < 0.05f) {
            trigger_shatter(ball, "Stopped after death_pending fall", out_events);
        }
    }

    // --- Phase 9: Evaluate E: and N: trigger volumes ---
    process_triggers(ball, world, out_events);

    // --- Phase 10: Visual rolling quaternion, hamster yaw/trot/pitch, & camera target ---
    update_visual_transforms(ball, displacement);
}

int BallPhysics::advance_frame(BallState& ball,
                               const CollisionWorld& world,
                               float frame_dt_seconds,
                               float& accumulator_seconds,
                               const hb::math::Vec3& input_dir_3d,
                               float input_magnitude,
                               std::vector<PhysicsEvent>* out_events) {
    // Cap incoming frame dt to 0.25s to prevent spiral of death on hitches.
    const float clamped_dt = std::clamp(frame_dt_seconds, 0.0f, 0.25f);
    accumulator_seconds += clamped_dt;

    int steps = 0;
    while (accumulator_seconds >= BallState::kFixedDt &&
           steps < BallState::kMaxSubstepsPerFrame) {
        if (input_magnitude > 0.0f && input_dir_3d.length_sq() > 1e-8f) {
            apply_force_v2(ball, input_dir_3d.normalized(), input_magnitude);
        }
        step_fixed(ball, world, out_events);
        accumulator_seconds -= BallState::kFixedDt;
        ++steps;
    }
    return steps;
}

}  // namespace hb::physics

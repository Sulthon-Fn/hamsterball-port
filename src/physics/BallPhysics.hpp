#pragma once

#include "math/MathTypes.hpp"
#include "physics/CollisionWorld.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace hb::physics {

/** Active gravity plane (Ball+0x748, SPEC_M2.md §1.3). */
enum class GravityPlane : int32_t {
    StandardY = 0,  // (0, -1, 0) — all normal races
    TiltedX = 1,    // (-1, 0, 0) — Up Race (E:GRAVITY(X))
    PlaneZ = 2,     // (0, 0, +1) — Odd Race (E:GRAVITY(Z))
};

/** Selected hamster inner mesh frame (SPEC_M2.md §5.3). */
enum class HamsterAnimFrame : uint8_t {
    Waiting = 0,  // Hamster-Waiting.MESH
    Trot1 = 1,    // Hamster-Trot1.MESH
    Trot2 = 2,    // Hamster-Trot2.MESH
    Trot3 = 3,    // Hamster-Trot3.MESH
};

/** Recorded gameplay event emitted during a physics tick (for tests, HUD, audio). */
struct PhysicsEvent {
    enum class Type : uint8_t {
        WallBounce,
        FloorContact,
        TriggerEntered,
        DizzyTriggered,
        Shattered,
        Respawned,
        GoalReached,
    };

    Type type = Type::FloorContact;
    TriggerKind trigger = TriggerKind::None;
    std::string detail;
    hb::math::Vec3 position{};
    hb::math::Vec3 normal{};
    float impact_speed = 0.0f;
};

/**
 * Complete runtime state of a Hamsterball player/AI ball.
 * Follows verified SPEC_M2.md constants (100 Hz fixed tick, units-per-tick velocity).
 */
struct BallState {
    // Verified Athena Engine constants (SPEC_M2.md §1.1-1.5)
    static constexpr float kFixedDt = 0.01f;             // 100 Hz (App+0x16C = 100)
    static constexpr int kMaxSubstepsPerFrame = 10;      // App_Run catch-up cap
    static constexpr float kNormalRadius = 26.0f;        // Ball+0x284 (player default)
    static constexpr float kShrunkRadius = 13.0f;        // Ball_Shrink (Odd Race)
    static constexpr float kEightBallRadius = 35.0f;     // Ball_InitPhysicsDefaults (8-ball)
    static constexpr float kDefaultMaxSpeed = 6.0f;      // units/tick (600 units/s at 100 Hz)
    static constexpr float kShrunkMaxSpeed = 2.5f;       // Ball_Shrink
    static constexpr float kHardSpeedLimit = 1000.0f;    // CollisionMesh+0xC70
    static constexpr float kFrictionDamping = 0.555f;    // CollisionMesh+0xC68
    static constexpr float kGravityPerTick = 0.14f;      // units/tick^2 (~1400 units/s^2)
    static constexpr float kWallRestitution = 0.42f;     // wall bounce elasticity
    static constexpr float kFloorRestitution = 0.25f;    // floor bounce elasticity
    static constexpr float kMeshBaseRadius = 27.0f;      // Sphere.MESH scale denominator (0x4CF39C)
    static constexpr int kMaxSlideIterations = 3;        // CollisionMesh+0xC60

    // Core kinematics (world units; velocity is in world units per 100 Hz tick)
    hb::math::Vec3 position{0.0f, 0.0f, 0.0f};
    hb::math::Vec3 prev_position{0.0f, 0.0f, 0.0f};
    /** Persistent physics velocity (CollisionMesh+0xCA4..0xCAC), units/tick. */
    hb::math::Vec3 velocity{0.0f, 0.0f, 0.0f};
    /** Ephemeral force accumulator (Ball+0x170..0x178), cleared every tick. */
    hb::math::Vec3 force_accum{0.0f, 0.0f, 0.0f};

    float radius = kNormalRadius;
    float max_speed = kDefaultMaxSpeed;
    float speed_scale = 1.0f;
    float gravity_scale = 1.0f;
    float friction_damping = kFrictionDamping;
    GravityPlane gravity_plane = GravityPlane::StandardY;

    // Ground, LGP, and surface flags
    bool on_ground = false;
    hb::math::Vec3 ground_normal{0.0f, 1.0f, 0.0f};
    /** Last Grounded Position (Ball+0x2DC..0x2E4), updated on every Type-2 surface hit. */
    hb::math::Vec3 last_grounded_pos{0.0f, 0.0f, 0.0f};
    bool has_lgp = false;

    bool sweat_flag = false;            // Ball+0x260 (grip-climbing on steep slopes)
    bool sweat_flash_active = false;    // ToggleTimer.active (+0x268)
    int32_t sweat_flash_counter = 0;    // ToggleTimer.counter (+0x270, period = 20)

    bool is_shrunk = false;             // Ball+0xC4C (Odd Race E:SHRINK/E:GROW)
    bool in_tube = false;               // Ball+0x324 (0.0x input force)
    bool on_ice = false;                // Ball+0xC5C (0.20x input force)
    bool in_water = false;              // Ball+0x2D5
    int32_t water_timer = 0;            // Ball+0x2D8 (10 ticks)
    bool in_tarpit = false;             // Ball+0x2CC (permanent force_disable until respawn)
    bool goal_reached = false;          // N:GOAL

    // Dizzy, shatter, fall-off & respawn state machine (SPEC_M2.md §1.7)
    bool death_pending = false;         // Ball+0x2E9 (sticky until respawn)
    bool needs_respawn = false;         // Ball+0x2E8
    int32_t bounce_count = 0;           // Ball+0x2EC
    int32_t impact_count = 0;           // Ball+0x2F0 (100 -> 0; >=81 blocks input, 1..80 = 0.25x)
    int32_t dizzy_immunity_timer = 0;   // Ball+0x2F4 (E:NODIZZY<TIME>)
    int32_t no_control_timer = 0;       // Ball+0x808 (N:NOCONTROL, E:JUMP)
    int32_t jump_cooldown = 0;          // E:JUMP 10-tick cooldown
    int32_t airborne_ticks = 0;
    float fall_distance = 0.0f;

    bool is_stunned = false;            // Ball+0x2F9 (respawn stun)
    bool show_stars = false;            // Ball+0x2F8 (8 converging stars)
    float alpha = 1.0f;                 // Ball+0x2FC (0.0 -> 1.0 fade-in)
    int32_t stun_timer = 0;             // Ball+0x300 (150 -> 0)

    int32_t dizzy_total_count = 0;
    int32_t broken_total_count = 0;

    // Camera smooth display target (Ball+0x758..0x769)
    hb::math::Vec3 display_pos{0.0f, 0.0f, 0.0f};
    float cam_follow_factor = 1.0f;     // Ball+0x764
    bool cam_snap_flag = false;         // Ball+0x769

    // Visual transforms for Sphere.MESH & Hamster-*.MESH (SPEC_M2.md §5)
    hb::math::Quat sphere_rotation = hb::math::Quat::identity();
    float hamster_yaw = 0.0f;           // smoothed facing angle (radians)
    float hamster_target_yaw = 0.0f;    // Ball+0x198
    bool hamster_yaw_forced = false;    // Ball+0x19C (faster turn when input active)
    float hamster_anim_phase = 0.0f;    // Ball+0x150 ([0, 3) cycle)
    HamsterAnimFrame hamster_frame = HamsterAnimFrame::Waiting;
    float hamster_pitch = 0.0f;         // centrifuge tumble pitch inside ball (radians)
    float hamster_spin_speed = 0.0f;

    uint64_t tick_count = 0;

    [[nodiscard]] hb::math::Vec3 gravity_dir() const;
    [[nodiscard]] hb::math::Vec3 up_dir() const { return -gravity_dir(); }
    [[nodiscard]] float mesh_scale() const { return radius / kMeshBaseRadius; }

    /** Computes world transform matrix for Sphere.MESH (and Sphere+Tar.MESH). */
    [[nodiscard]] hb::math::Mat4 sphere_model_matrix(float interp_alpha = 1.0f) const;

    /** Computes world transform matrix for Hamster-Waiting / Hamster-Trot1..3 (counter-rotated). */
    [[nodiscard]] hb::math::Mat4 hamster_model_matrix(float interp_alpha = 1.0f) const;

    /** Computes interpolated center position between prev_position and position. */
    [[nodiscard]] hb::math::Vec3 interpolated_position(float interp_alpha) const {
        return hb::math::Vec3::lerp(prev_position, position, interp_alpha);
    }
};

/**
 * Pure C++20 fixed-timestep ball physics simulator (SPEC_M2.md §1, §2, §5).
 * No third-party physics library dependencies.
 */
class BallPhysics {
public:
    /** Resets ball at the given world position with snapped camera and neutral state. */
    static void reset(BallState& ball, const hb::math::Vec3& spawn_pos);

    /**
     * Applies a directional force matching Ball_ApplyForceV2 (0x004016F0), including
     * all guard checks, state multipliers, and gravity-plane facing angle update.
     */
    static void apply_force_v2(BallState& ball,
                               const hb::math::Vec3& dir,
                               float magnitude);

    /** Grants dizzy immunity matching Ball_DizzyImmunity (0x00402400). */
    static void grant_dizzy_immunity(BallState& ball, int32_t frames);

    /** Applies Odd Race E:SHRINK / E:GROW (0x00402200 / 0x00402270). */
    static void shrink(BallState& ball);
    static void grow(BallState& ball);

    /**
     * Advances a single fixed 100 Hz simulation tick (dt = 0.01f).
     * Emits gameplay/collision events into out_events (if non-null).
     */
    static void step_fixed(BallState& ball,
                           const CollisionWorld& world,
                           std::vector<PhysicsEvent>* out_events = nullptr);

    /**
     * Fixed-timestep accumulator helper for variable-framerate loops (60/90/120/144 Hz).
     * Returns the number of fixed 100 Hz steps executed this frame.
     */
    static int advance_frame(BallState& ball,
                             const CollisionWorld& world,
                             float frame_dt_seconds,
                             float& accumulator_seconds,
                             const hb::math::Vec3& input_dir_3d,
                             float input_magnitude,
                             std::vector<PhysicsEvent>* out_events = nullptr);

    /** Respawns the ball at the nearest qualifying SAFESPOT via LGP (Ball_FindClosestRespawnPoint). */
    static bool respawn_at_safespot(BallState& ball,
                                    const CollisionWorld& world,
                                    std::vector<PhysicsEvent>* out_events = nullptr);

private:
    static void apply_dizzy_trajectory(BallState& ball,
                                       std::vector<PhysicsEvent>* out_events);
    static void trigger_shatter(BallState& ball,
                                const char* reason,
                                std::vector<PhysicsEvent>* out_events);
    static void process_triggers(BallState& ball,
                                 const CollisionWorld& world,
                                 std::vector<PhysicsEvent>* out_events);
    static void update_visual_transforms(BallState& ball, const hb::math::Vec3& displacement);
};

}  // namespace hb::physics

#pragma once

#include "core/MeshWorldLoader.hpp"
#include "math/MathTypes.hpp"

#include <string>
#include <vector>

namespace hb::camera {

enum class FollowMode : uint8_t {
    RaceFollow = 0,  // Default follow + optional CameraLocus spline blend
    ArenaFixed = 1,  // Fixed overhead CAMERALOOKAT (angle = 45 deg, dist = 800)
};

/**
 * Hamsterball High-Isometric FollowCamera (Scene_SetCamera 0x00419FA0, SPEC_M2.md §4).
 *
 * Features:
 * - High isometric orbital placement: orbit_dir = normalize(cos(angle), 0.9, sin(angle))
 * - Per-race <CAM> angles from RaceData.xml (e.g. LevelCascade = 0.64 rad)
 * - CameraLocus cubic spline path rail (Spline_EvalCubic + 8-sample gradient descent,
 *   0.95 damping, 700-unit max offset clamp)
 * - Camera shake & instant snap on spawn/respawn
 */
class FollowCamera {
public:
    static constexpr float kDefaultTiltY = 0.9f;           // Scene_SetCamera (0x419FA0)
    static constexpr float kRaceOrbitDist = 480.0f;        // Typical race follow distance
    static constexpr float kArenaOrbitDist = 800.0f;       // CameraLookAt (0x413280)
    static constexpr float kPathDamping = 0.95f;           // CameraLocus spring damping
    static constexpr float kPathMaxOffset = 700.0f;        // _DAT_004CFF78
    static constexpr float kFovYDeg = 45.0f;
    static constexpr float kNearPlane = 10.0f;
    static constexpr float kFarPlane = 15000.0f;

    /** Configures camera from loaded MeshWorld (CameraLocus spline, CAMERALOOKAT, & <CAM> angle). */
    void configure_for_world(const hb::core::MeshWorld& world,
                             const std::string& level_filename_hint = "");

    /** Sets explicit isometric orbit angle (radians) and distance (world units). */
    void set_orbit(float angle_rad, float distance = kRaceOrbitDist);

    /** Snaps target immediately without smoothing (spawn / respawn / mode switch). */
    void snap_to(const hb::math::Vec3& focus_pos);

    /** Triggers camera shake (±amplitude units, decays smoothly). */
    void add_shake(float amplitude = 50.0f);

    /** Updates camera target & eye position (call once per fixed physics tick or render frame). */
    void update(const hb::math::Vec3& ball_display_pos, float dt_seconds);

    /** Evaluates the CameraLocus cubic spline at parameter t in [0, N-1]. */
    [[nodiscard]] hb::math::Vec3 evaluate_locus_spline(float t) const;

    /** Looks up RaceData.xml <CAM> angle (in radians) from level filename (e.g. "LevelCascade"). */
    [[nodiscard]] static float lookup_race_cam_angle(const std::string& level_filename);

    [[nodiscard]] hb::math::Mat4 view_matrix() const;
    [[nodiscard]] hb::math::Mat4 proj_matrix(float aspect) const;
    [[nodiscard]] hb::math::Mat4 view_proj_matrix(float aspect) const {
        return proj_matrix(aspect) * view_matrix();
    }

    [[nodiscard]] hb::math::Vec3 eye() const { return eye_; }
    [[nodiscard]] hb::math::Vec3 target() const { return target_; }
    [[nodiscard]] hb::math::Vec3 forward_vector() const;
    [[nodiscard]] hb::math::Vec3 right_vector() const;
    [[nodiscard]] float orbit_angle() const { return orbit_angle_; }
    [[nodiscard]] float orbit_distance() const { return orbit_dist_; }
    [[nodiscard]] bool has_camera_locus() const { return locus_points_.size() >= 2; }
    [[nodiscard]] float locus_param() const { return locus_param_; }
    [[nodiscard]] FollowMode mode() const { return mode_; }

private:
    void advance_locus_param(const hb::math::Vec3& target_pos, bool global_init);
    void recompute_eye();

    FollowMode mode_ = FollowMode::RaceFollow;
    float orbit_angle_ = 0.64f;
    float orbit_dist_ = kRaceOrbitDist;
    float tilt_y_ = kDefaultTiltY;

    hb::math::Vec3 target_{0.0f, 0.0f, 0.0f};
    hb::math::Vec3 eye_{0.0f, 300.0f, -300.0f};
    hb::math::Vec3 locus_offset_{0.0f, 0.0f, 0.0f};

    std::vector<hb::math::Vec3> locus_points_;
    float locus_param_ = 0.0f;
    bool locus_initialized_ = false;

    float shake_amplitude_ = 0.0f;
    float shake_phase_ = 0.0f;
};

}  // namespace hb::camera

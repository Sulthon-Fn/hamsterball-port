#include "camera/FollowCamera.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>

namespace hb::camera {

namespace {

std::string to_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

/** Catmull-Rom cubic evaluation matching Spline_EvalCubic (0x00467B40) polynomial form. */
float catmull_rom(float p0, float p1, float p2, float p3, float u) {
    const float u2 = u * u;
    const float u3 = u2 * u;
    return 0.5f * ((2.0f * p1) +
                   (-p0 + p2) * u +
                   (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * u2 +
                   (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * u3);
}

}  // namespace

float FollowCamera::lookup_race_cam_angle(const std::string& level_filename) {
    const std::string low = to_lower(level_filename);
    // Exact values verified from originals/installed/extracted/RaceData.xml (SPEC_M2.md §4.3)
    if (low.find("level1") != std::string::npos || low.find("beginner") != std::string::npos ||
        low.find("warmup") != std::string::npos) {
        return 2.57f;
    }
    if (low.find("cascade") != std::string::npos || low.find("level2") != std::string::npos) {
        return 0.64f;
    }
    if (low.find("intermediate") != std::string::npos || low.find("level3") != std::string::npos) {
        return 0.0f;
    }
    if (low.find("dizzy") != std::string::npos) {
        return 0.88f;
    }
    if (low.find("tower") != std::string::npos || low.find("level4") != std::string::npos) {
        return 0.03f;
    }
    if (low.find("uprace") != std::string::npos || low.find("levelup") != std::string::npos) {
        return 0.33f;
    }
    if (low.find("odd") != std::string::npos || low.find("level6") != std::string::npos) {
        return 1.28f;
    }
    if (low.find("toob") != std::string::npos) {
        return 0.13f;
    }
    if (low.find("glass") != std::string::npos) {
        return 0.71f;
    }
    if (low.find("sky") != std::string::npos) {
        return 0.44f;
    }
    if (low.find("impossible") != std::string::npos) {
        return 0.50f;
    }
    return 0.64f;
}

void FollowCamera::configure_for_world(const hb::core::MeshWorld& world,
                                       const std::string& level_filename_hint) {
    locus_points_.clear();
    locus_param_ = 0.0f;
    locus_initialized_ = false;
    locus_offset_ = {};
    shake_amplitude_ = 0.0f;
    mode_ = FollowMode::RaceFollow;

    orbit_angle_ = lookup_race_cam_angle(level_filename_hint);
    orbit_dist_ = kRaceOrbitDist;
    tilt_y_ = kDefaultTiltY;

    // Look for Arena CAMERALOOKAT refpoint (CameraLookAt 0x00413280).
    for (const auto& rp : world.ref_points) {
        if (to_lower(rp.name).find("cameralookat") != std::string::npos) {
            mode_ = FollowMode::ArenaFixed;
            orbit_angle_ = 45.0f * hb::math::kDegToRad;
            orbit_dist_ = kArenaOrbitDist;
            target_ = hb::math::Vec3(rp.position);
            recompute_eye();
            break;
        }
    }

    // Load CameraLocus spline if present in Section 2 splines.
    for (const auto& sp : world.splines) {
        if (to_lower(sp.name).find("cameralocus") != std::string::npos && sp.points.size() >= 2) {
            locus_points_.reserve(sp.points.size());
            for (const auto& pt : sp.points) {
                locus_points_.emplace_back(pt);
            }
            break;
        }
    }
}

void FollowCamera::set_orbit(float angle_rad, float distance) {
    orbit_angle_ = angle_rad;
    orbit_dist_ = std::max(distance, 80.0f);
    recompute_eye();
}

void FollowCamera::snap_to(const hb::math::Vec3& focus_pos) {
    if (mode_ == FollowMode::ArenaFixed) {
        recompute_eye();
        return;
    }
    target_ = focus_pos;
    locus_offset_ = {};
    if (has_camera_locus()) {
        advance_locus_param(focus_pos, true);
        locus_initialized_ = true;
    }
    recompute_eye();
}

void FollowCamera::add_shake(float amplitude) {
    shake_amplitude_ = std::max(shake_amplitude_, std::clamp(amplitude, 0.0f, 120.0f));
}

hb::math::Vec3 FollowCamera::evaluate_locus_spline(float t) const {
    if (locus_points_.empty()) {
        return {};
    }
    if (locus_points_.size() == 1) {
        return locus_points_.front();
    }

    const int n = static_cast<int>(locus_points_.size());
    const float clamped = std::clamp(t, 0.0f, static_cast<float>(n - 1));
    int seg = static_cast<int>(std::floor(clamped));
    if (seg >= n - 1) {
        seg = n - 2;
    }
    const float u = clamped - static_cast<float>(seg);

    const auto& p0 = locus_points_[static_cast<size_t>(std::max(0, seg - 1))];
    const auto& p1 = locus_points_[static_cast<size_t>(seg)];
    const auto& p2 = locus_points_[static_cast<size_t>(std::min(n - 1, seg + 1))];
    const auto& p3 = locus_points_[static_cast<size_t>(std::min(n - 1, seg + 2))];

    return {
        catmull_rom(p0.x, p1.x, p2.x, p3.x, u),
        catmull_rom(p0.y, p1.y, p2.y, p3.y, u),
        catmull_rom(p0.z, p1.z, p2.z, p3.z, u),
    };
}

void FollowCamera::advance_locus_param(const hb::math::Vec3& target_pos, bool global_init) {
    if (!has_camera_locus()) {
        return;
    }

    const float max_t = static_cast<float>(locus_points_.size() - 1);

    if (global_init) {
        // Coarse global search across the entire spline on first frame (Gear_AdvanceAlongPath init)
        float best_t = 0.0f;
        float best_d2 = std::numeric_limits<float>::max();
        const int samples = static_cast<int>(locus_points_.size()) * 16;
        for (int i = 0; i <= samples; ++i) {
            const float cand_t = (max_t * static_cast<float>(i)) / static_cast<float>(samples);
            const hb::math::Vec3 pt = evaluate_locus_spline(cand_t);
            const float dx = pt.x - target_pos.x;
            const float dz = pt.z - target_pos.z;
            const float d2 = dx * dx + dz * dz;
            if (d2 < best_d2) {
                best_d2 = d2;
                best_t = cand_t;
            }
        }
        locus_param_ = best_t;
    }

    // 8-sample local gradient descent around locus_param_ (Gear_AdvanceAlongPath 0x00418930)
    constexpr float kOffsets[8] = {-0.001f, 0.001f, -0.01f, 0.01f, -0.05f, 0.05f, -0.2f, 0.2f};
    const int iters = global_init ? 16 : 2;
    for (int it = 0; it < iters; ++it) {
        const hb::math::Vec3 cur_pt = evaluate_locus_spline(locus_param_);
        float best_t = locus_param_;
        float best_d2 = (cur_pt.x - target_pos.x) * (cur_pt.x - target_pos.x) +
                        (cur_pt.z - target_pos.z) * (cur_pt.z - target_pos.z);
        for (float off : kOffsets) {
            const float cand_t = std::clamp(locus_param_ + off, 0.0f, max_t);
            const hb::math::Vec3 pt = evaluate_locus_spline(cand_t);
            const float d2 = (pt.x - target_pos.x) * (pt.x - target_pos.x) +
                             (pt.z - target_pos.z) * (pt.z - target_pos.z);
            if (d2 < best_d2) {
                best_d2 = d2;
                best_t = cand_t;
            }
        }
        if (best_t == locus_param_) {
            break;
        }
        locus_param_ = best_t;
    }
}

void FollowCamera::update(const hb::math::Vec3& ball_display_pos, float dt_seconds) {
    if (mode_ == FollowMode::ArenaFixed) {
        recompute_eye();
        return;
    }

    // Mode 1/2: Follow ball display_pos with optional CameraLocus spline rail pull
    hb::math::Vec3 desired_offset{};
    if (has_camera_locus()) {
        advance_locus_param(ball_display_pos, !locus_initialized_);
        locus_initialized_ = true;

        const hb::math::Vec3 rail_pt = evaluate_locus_spline(locus_param_);
        // Pull camera slightly toward the CameraLocus spline on XZ while keeping ball framed
        hb::math::Vec3 to_rail{rail_pt.x - ball_display_pos.x, 0.0f, rail_pt.z - ball_display_pos.z};
        const float dist = to_rail.length();
        if (dist > kPathMaxOffset) {
            to_rail = to_rail * (kPathMaxOffset / dist);
        }
        // Subtle 20% rail bias so the ball stays centered while previewing upcoming turns
        desired_offset = to_rail * 0.20f;
    }

    // Spring damping (0.95 per tick, SPEC_M2.md §4.2)
    locus_offset_ = locus_offset_ * kPathDamping + desired_offset * (1.0f - kPathDamping);
    target_ = ball_display_pos + locus_offset_;

    // Camera shake decay
    if (shake_amplitude_ > 0.05f) {
        shake_phase_ += std::max(dt_seconds, 0.01f) * 65.0f;
        const hb::math::Vec3 shake_vec{
            std::sin(shake_phase_ * 1.7f) * shake_amplitude_,
            std::cos(shake_phase_ * 2.3f) * shake_amplitude_ * 0.5f,
            std::sin(shake_phase_ * 1.3f + 1.1f) * shake_amplitude_,
        };
        target_ += shake_vec;
        shake_amplitude_ *= 0.88f;
    } else {
        shake_amplitude_ = 0.0f;
    }

    recompute_eye();
}

void FollowCamera::recompute_eye() {
    // Scene_SetCamera (0x00419FA0) Mode 5: orbit_dir = normalize(cos(angle), 0.9, sin(angle))
    const hb::math::Vec3 orbit_dir =
        hb::math::Vec3{std::cos(orbit_angle_), tilt_y_, std::sin(orbit_angle_)}.normalized(
            {0.0f, 0.7071f, 0.7071f});
    eye_ = target_ + orbit_dir * orbit_dist_;
}

hb::math::Vec3 FollowCamera::forward_vector() const {
    return (target_ - eye_).normalized({0.0f, 0.0f, 1.0f});
}

hb::math::Vec3 FollowCamera::right_vector() const {
    const hb::math::Vec3 up{0.0f, 1.0f, 0.0f};
    return up.cross(forward_vector()).normalized({1.0f, 0.0f, 0.0f});
}

hb::math::Mat4 FollowCamera::view_matrix() const {
    return hb::math::Mat4::look_at_lh(eye_, target_, {0.0f, 1.0f, 0.0f});
}

hb::math::Mat4 FollowCamera::proj_matrix(float aspect) const {
    return hb::math::Mat4::perspective_lh_gl(kFovYDeg * hb::math::kDegToRad, aspect,
                                             kNearPlane, kFarPlane);
}

}  // namespace hb::camera

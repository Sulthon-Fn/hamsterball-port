#pragma once

#include "math/MathTypes.hpp"

#include <algorithm>
#include <cmath>

namespace hb::camera {

/** Debug WASD + Mouse-drag free camera matching D3D8 LH world space. */
class FreeCamera {
public:
    void look_at(const hb::math::Vec3& eye, const hb::math::Vec3& target) {
        position_ = eye;
        const hb::math::Vec3 dir = (target - eye).normalized({0.0f, 0.0f, 1.0f});
        yaw_ = std::atan2(dir.x, dir.z);
        pitch_ = std::asin(std::clamp(dir.y, -0.99f, 0.99f));
    }

    void rotate(float dx_px, float dy_px, float sensitivity = 0.005f) {
        yaw_ += dx_px * sensitivity;
        pitch_ = std::clamp(pitch_ - dy_px * sensitivity, -1.52f, 1.52f);
    }

    void move(float forward_axis, float right_axis, float up_axis, float dt_sec, bool fast = false) {
        const float spd = speed_ * (fast ? 3.0f : 1.0f) * dt_sec;
        position_ += forward_vector() * (forward_axis * spd);
        position_ += right_vector() * (right_axis * spd);
        position_ += hb::math::Vec3{0.0f, 1.0f, 0.0f} * (up_axis * spd);
    }

    void set_speed(float s) { speed_ = std::max(s, 10.0f); }

    [[nodiscard]] hb::math::Vec3 position() const { return position_; }

    [[nodiscard]] hb::math::Vec3 forward_vector() const {
        const float cp = std::cos(pitch_);
        return {std::sin(yaw_) * cp, std::sin(pitch_), std::cos(yaw_) * cp};
    }

    [[nodiscard]] hb::math::Vec3 right_vector() const {
        const hb::math::Vec3 up{0.0f, 1.0f, 0.0f};
        return up.cross(forward_vector()).normalized({1.0f, 0.0f, 0.0f});
    }

    [[nodiscard]] hb::math::Mat4 view_matrix() const {
        return hb::math::Mat4::look_at_lh(position_, position_ + forward_vector(),
                                          {0.0f, 1.0f, 0.0f});
    }

    [[nodiscard]] hb::math::Mat4 proj_matrix(float aspect) const {
        return hb::math::Mat4::perspective_lh_gl(45.0f * hb::math::kDegToRad, aspect, 10.0f,
                                                 15000.0f);
    }

    [[nodiscard]] hb::math::Mat4 view_proj_matrix(float aspect) const {
        return proj_matrix(aspect) * view_matrix();
    }

private:
    hb::math::Vec3 position_{0.0f, 300.0f, -300.0f};
    float yaw_ = 0.0f;
    float pitch_ = -0.5f;
    float speed_ = 450.0f;
};

}  // namespace hb::camera

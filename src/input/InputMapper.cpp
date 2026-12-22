#include "input/InputMapper.hpp"

#include <algorithm>
#include <cmath>

#if defined(HAMSTERBALL_HAS_SDL3)
#include <SDL3/SDL_mouse.h>
#endif

namespace hb::input {

InputMapper::InputMapper(const InputConfig& cfg) : config_(cfg) {}

void InputMapper::begin_tick() {
    mouse_dx_ = 0.0f;
    mouse_dy_ = 0.0f;
    touch_dx_ = 0.0f;
    touch_dy_ = 0.0f;
    pause_edge_ = false;
    respawn_edge_ = false;
    camera_toggle_edge_ = false;
}

void InputMapper::reset_all() {
    begin_tick();
    key_up_ = false;
    key_down_ = false;
    key_left_ = false;
    key_right_ = false;
    pad_x_ = 0.0f;
    pad_y_ = 0.0f;
    touch_active_ = false;
    active_finger_ = -1;
    for (auto& f : fingers_) {
        f = TrackedFinger{};
    }
    gesture_max_fingers_ = 0;
    gesture_any_drag_ = false;
}

void InputMapper::set_keyboard_directions(bool up, bool down, bool left, bool right) {
    key_up_ = up;
    key_down_ = down;
    key_left_ = left;
    key_right_ = right;
}

void InputMapper::feed_mouse_delta(float dx_px, float dy_px) {
    mouse_dx_ += dx_px;
    mouse_dy_ += dy_px;
}

void InputMapper::feed_gamepad_axes(float raw_x_norm, float raw_y_norm) {
    pad_x_ = std::clamp(raw_x_norm, -1.0f, 1.0f);
    pad_y_ = std::clamp(raw_y_norm, -1.0f, 1.0f);
}

bool InputMapper::is_touch_control_finger(int64_t finger_id) const {
    for (const auto& f : fingers_) {
        if (f.active && f.id == finger_id) {
            return f.zone != TouchZone::Trackpad;
        }
    }
    return false;
}

void InputMapper::feed_touch_down(int64_t finger_id, float norm_x, float norm_y) {
    TouchZone zone = TouchZone::Trackpad;
    if (norm_x <= 0.16f && norm_y <= 0.16f) {
        zone = TouchZone::ResetCorner;
    } else if (norm_x >= 0.84f && norm_y <= 0.16f) {
        zone = TouchZone::CameraCorner;
    }

    TrackedFinger* slot = nullptr;
    for (auto& f : fingers_) {
        if (f.active && f.id == finger_id) {
            slot = &f;
            break;
        }
    }
    if (slot == nullptr) {
        for (auto& f : fingers_) {
            if (!f.active) {
                slot = &f;
                break;
            }
        }
    }
    if (slot != nullptr) {
        slot->active = true;
        slot->id = finger_id;
        slot->start_x = norm_x;
        slot->start_y = norm_y;
        slot->max_travel = 0.0f;
        slot->zone = zone;
    }

    int active_count = 0;
    for (const auto& f : fingers_) {
        if (f.active) {
            ++active_count;
        }
    }
    gesture_max_fingers_ = std::max(gesture_max_fingers_, active_count);

    if (zone == TouchZone::Trackpad && !touch_active_) {
        touch_active_ = true;
        active_finger_ = finger_id;
        touch_anchor_x_ = norm_x;
        touch_anchor_y_ = norm_y;
        touch_cur_x_ = norm_x;
        touch_cur_y_ = norm_y;
    }
}

void InputMapper::feed_touch_motion(int64_t finger_id,
                                    float norm_x,
                                    float norm_y,
                                    float dx_norm,
                                    float dy_norm) {
    TrackedFinger* slot = nullptr;
    for (auto& f : fingers_) {
        if (f.active && f.id == finger_id) {
            slot = &f;
            break;
        }
    }

    if (slot == nullptr) {
        feed_touch_down(finger_id, norm_x, norm_y);
        for (auto& f : fingers_) {
            if (f.active && f.id == finger_id) {
                slot = &f;
                break;
            }
        }
    }

    if (slot != nullptr) {
        const float travel = std::hypot(norm_x - slot->start_x, norm_y - slot->start_y);
        slot->max_travel = std::max(slot->max_travel, travel);
        if (slot->max_travel > 0.035f) {
            gesture_any_drag_ = true;
        }
        if (slot->zone != TouchZone::Trackpad) {
            return;
        }
    }

    if (!touch_active_) {
        touch_active_ = true;
        active_finger_ = finger_id;
        touch_anchor_x_ = norm_x;
        touch_anchor_y_ = norm_y;
        touch_cur_x_ = norm_x;
        touch_cur_y_ = norm_y;
    }
    if (finger_id != active_finger_) {
        return;
    }
    touch_cur_x_ = norm_x;
    touch_cur_y_ = norm_y;
    touch_dx_ += dx_norm;
    touch_dy_ += dy_norm;
}

void InputMapper::feed_touch_up(int64_t finger_id) {
    for (auto& f : fingers_) {
        if (f.active && f.id == finger_id) {
            if (f.zone == TouchZone::ResetCorner && f.max_travel < 0.05f) {
                respawn_edge_ = true;
            } else if (f.zone == TouchZone::CameraCorner && f.max_travel < 0.05f) {
                camera_toggle_edge_ = true;
            }
            f = TrackedFinger{};
            break;
        }
    }

    if (touch_active_ && finger_id == active_finger_) {
        touch_active_ = false;
        active_finger_ = -1;
        touch_dx_ = 0.0f;
        touch_dy_ = 0.0f;
    }

    int remaining = 0;
    for (const auto& f : fingers_) {
        if (f.active) {
            ++remaining;
        }
    }
    if (remaining == 0) {
        if (gesture_max_fingers_ == 2 && !gesture_any_drag_) {
            respawn_edge_ = true;
        }
        gesture_max_fingers_ = 0;
        gesture_any_drag_ = false;
    }
}

void InputMapper::feed_touch_cancel(int64_t finger_id) {
    for (auto& f : fingers_) {
        if (f.active && f.id == finger_id) {
            f = TrackedFinger{};
            break;
        }
    }

    if (touch_active_ && finger_id == active_finger_) {
        touch_active_ = false;
        active_finger_ = -1;
        touch_dx_ = 0.0f;
        touch_dy_ = 0.0f;
    }

    int remaining = 0;
    for (const auto& f : fingers_) {
        if (f.active) {
            ++remaining;
        }
    }
    if (remaining == 0) {
        gesture_max_fingers_ = 0;
        gesture_any_drag_ = false;
    }
}

#if defined(HAMSTERBALL_HAS_SDL3)
bool InputMapper::process_sdl_event(const SDL_Event& ev, bool mouse_captured) {
    switch (ev.type) {
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP: {
            const bool down = (ev.type == SDL_EVENT_KEY_DOWN);
            switch (ev.key.scancode) {
                case SDL_SCANCODE_UP:
                case SDL_SCANCODE_W:
                    key_up_ = down;
                    return true;
                case SDL_SCANCODE_DOWN:
                case SDL_SCANCODE_S:
                    key_down_ = down;
                    return true;
                case SDL_SCANCODE_LEFT:
                case SDL_SCANCODE_A:
                    key_left_ = down;
                    return true;
                case SDL_SCANCODE_RIGHT:
                case SDL_SCANCODE_D:
                    key_right_ = down;
                    return true;
                case SDL_SCANCODE_P:
                case SDL_SCANCODE_ESCAPE:
                    if (down && !ev.key.repeat) {
                        pause_edge_ = true;
                    }
                    return true;
                case SDL_SCANCODE_R:
                    if (down && !ev.key.repeat) {
                        respawn_edge_ = true;
                    }
                    return true;
                default:
                    return false;
            }
        }

        case SDL_EVENT_MOUSE_MOTION:
            if (ev.motion.which == SDL_TOUCH_MOUSEID) {
                return false;
            }
            if (mouse_captured) {
                feed_mouse_delta(ev.motion.xrel, ev.motion.yrel);
                return true;
            }
            return false;

        case SDL_EVENT_FINGER_DOWN:
            feed_touch_down(static_cast<int64_t>(ev.tfinger.fingerID), ev.tfinger.x, ev.tfinger.y);
            return true;

        case SDL_EVENT_FINGER_MOTION:
            feed_touch_motion(static_cast<int64_t>(ev.tfinger.fingerID),
                              ev.tfinger.x, ev.tfinger.y, ev.tfinger.dx, ev.tfinger.dy);
            return true;

        case SDL_EVENT_FINGER_UP:
            feed_touch_up(static_cast<int64_t>(ev.tfinger.fingerID));
            return true;

        case SDL_EVENT_FINGER_CANCELED:
            feed_touch_cancel(static_cast<int64_t>(ev.tfinger.fingerID));
            return true;

        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            if (ev.gbutton.button == SDL_GAMEPAD_BUTTON_START) {
                pause_edge_ = true;
                return true;
            }
            if (ev.gbutton.button == SDL_GAMEPAD_BUTTON_BACK) {
                respawn_edge_ = true;
                return true;
            }
            if (ev.gbutton.button == SDL_GAMEPAD_BUTTON_NORTH) {
                camera_toggle_edge_ = true;
                return true;
            }
            return false;

        default:
            return false;
    }
}

void InputMapper::poll_sdl_gamepad(SDL_Gamepad* gamepad) {
    if (gamepad == nullptr) {
        pad_x_ = 0.0f;
        pad_y_ = 0.0f;
        return;
    }
    const float lx = static_cast<float>(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTX)) / 32767.0f;
    const float ly = static_cast<float>(SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTY)) / 32767.0f;

    float dx = lx;
    float dy = ly;
    if (SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_DPAD_LEFT)) {
        dx = -1.0f;
    } else if (SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) {
        dx = 1.0f;
    }
    if (SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_DPAD_UP)) {
        dy = -1.0f;
    } else if (SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_DPAD_DOWN)) {
        dy = 1.0f;
    }
    feed_gamepad_axes(dx, dy);
}
#endif

float InputMapper::mouse_force_scale() const {
    const float sens = std::clamp(config_.mouse_sensitivity, 0.0f, 1.0f);
    // Verified double formula from Board_GetInputForce3D (0x0041A9A0): sens * 0.16 + 0.10
    return static_cast<float>(static_cast<double>(sens) * 0.16 + 0.10);
}

InputState2D InputMapper::sample() const {
    InputState2D best;
    best.pause_pressed = pause_edge_;
    best.respawn_pressed = respawn_edge_;
    best.camera_toggle_pressed = camera_toggle_edge_;

    auto consider = [&](float mx, float my, float strength, float scale, InputSourceKind src) {
        if (strength <= 0.0f) {
            return;
        }
        const float cand_power = strength * scale;
        const float best_power = best.analog_strength * best.force_scale;
        if (cand_power > best_power) {
            best.move_x = mx;
            best.move_y = my;
            best.analog_strength = strength;
            best.force_scale = scale;
            best.source = src;
        }
    };

    // 1. Keyboard (4 directional inputs, normalized unit circle for diagonals)
    {
        float kx = 0.0f;
        float ky = 0.0f;
        if (key_left_) {
            kx -= 1.0f;
        }
        if (key_right_) {
            kx += 1.0f;
        }
        if (key_up_) {
            ky -= 1.0f;  // screen up = -Y (Ball_GetInputForce 0x46EC30)
        }
        if (key_down_) {
            ky += 1.0f;
        }
        const float len = std::hypot(kx, ky);
        if (len > 0.0f) {
            consider(kx / len, ky / len, 1.0f, config_.keyboard_force_scale,
                     InputSourceKind::Keyboard);
        }
    }

    // 2. Relative Mouse Delta (Desktop)
    {
        const float mag = std::hypot(mouse_dx_, mouse_dy_);
        if (mag > config_.mouse_deadzone_px) {
            const float full = std::max(config_.mouse_full_scale_px, 1.0f);
            const float strength = std::clamp((mag - config_.mouse_deadzone_px) / full, 0.0f, 1.0f);
            consider(mouse_dx_ / mag, mouse_dy_ / mag, strength, mouse_force_scale(),
                     InputSourceKind::Mouse);
        }
    }

    // 3. Gamepad Analog Stick (Scaled Radial Deadzone)
    {
        const float mag = std::hypot(pad_x_, pad_y_);
        const float dz = std::clamp(config_.gamepad_deadzone, 0.0f, 0.9f);
        if (mag > dz) {
            const float strength = std::clamp((mag - dz) / (1.0f - dz), 0.0f, 1.0f);
            consider(pad_x_ / mag, pad_y_ / mag, strength, config_.keyboard_force_scale,
                     InputSourceKind::Gamepad);
        }
    }

    // 4. Android Virtual Touch Trackpad / Virtual Stick
    if (touch_active_) {
        const float full = std::max(config_.touch_full_scale_norm, 1e-3f);
        if (config_.touch_relative_trackpad) {
            const float mag = std::hypot(touch_dx_, touch_dy_);
            if (mag > 0.001f) {
                const float strength = std::clamp(mag / (full * 0.35f), 0.0f, 1.0f);
                consider(touch_dx_ / mag, touch_dy_ / mag, strength, mouse_force_scale(),
                         InputSourceKind::TouchTrackpad);
            }
        } else {
            const float ox = touch_cur_x_ - touch_anchor_x_;
            const float oy = touch_cur_y_ - touch_anchor_y_;
            const float mag = std::hypot(ox, oy);
            if (mag > 0.005f) {
                const float strength = std::clamp(mag / full, 0.0f, 1.0f);
                consider(ox / mag, oy / mag, strength, mouse_force_scale(),
                         InputSourceKind::TouchTrackpad);
            }
        }
    }

    return best;
}

WorldForceInput InputMapper::project_to_world_force(const InputState2D& state,
                                                    const hb::math::Vec3& cam_right,
                                                    const hb::math::Vec3& cam_forward,
                                                    const hb::math::Vec3& gravity_up) {
    WorldForceInput out;
    out.source = state.source;
    if (state.source == InputSourceKind::None || state.analog_strength <= 0.0f) {
        return out;
    }

    const hb::math::Vec3 up = gravity_up.normalized({0.0f, 1.0f, 0.0f});

    // Project camera right & forward onto the movement plane perpendicular to gravity_up.
    hb::math::Vec3 right_plane = cam_right - up * cam_right.dot(up);
    hb::math::Vec3 fwd_plane = cam_forward - up * cam_forward.dot(up);

    if (fwd_plane.length_sq() <= 1e-6f) {
        // Camera looking straight down along gravity_up: derive forward from right x up.
        fwd_plane = right_plane.cross(up);
    }
    if (right_plane.length_sq() <= 1e-6f) {
        right_plane = up.cross(fwd_plane);
    }

    right_plane = right_plane.normalized({1.0f, 0.0f, 0.0f});
    fwd_plane = fwd_plane.normalized({0.0f, 0.0f, 1.0f});

    // Screen-up is move_y = -1 -> move along +fwd_plane; screen-right is move_x = +1 -> +right_plane.
    const hb::math::Vec3 raw_dir = right_plane * state.move_x - fwd_plane * state.move_y;
    const float len = raw_dir.length();
    if (len <= 1e-6f) {
        return out;
    }

    out.direction = raw_dir * (1.0f / len);
    out.magnitude = state.analog_strength * state.force_scale;
    return out;
}

}  // namespace hb::input

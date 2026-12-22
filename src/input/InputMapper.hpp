#pragma once

#include "math/MathTypes.hpp"

#include <cstddef>
#include <cstdint>

#if defined(HAMSTERBALL_HAS_SDL3)
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_gamepad.h>
#endif

namespace hb::input {

enum class InputSourceKind : uint8_t {
    None = 0,
    Keyboard,
    Mouse,
    Gamepad,
    TouchTrackpad,
};

/** Unified 2D control vector independent of physical input hardware (SPEC_M2.md §3.2). */
struct InputState2D {
    /** [-1, +1]: -1 = left on screen, +1 = right on screen. */
    float move_x = 0.0f;
    /** [-1, +1]: -1 = up/forward on screen, +1 = down/backward on screen. */
    float move_y = 0.0f;
    /** [0, 1]: analog throttle magnitude (1.0 for keyboard digital keys). */
    float analog_strength = 0.0f;
    /** Effective force scale matching Board_GetInputForce3D (0x41A9A0). */
    float force_scale = 0.0f;
    InputSourceKind source = InputSourceKind::None;
    bool pause_pressed = false;
    bool respawn_pressed = false;
    bool camera_toggle_pressed = false;
};

struct InputConfig {
    float keyboard_force_scale = 0.12f;    // 0x004D03B8 (SPEC_M2.md §3.1)
    float mouse_sensitivity = 0.5f;        // [0, 1] -> force = sens * 0.16 + 0.10 (default 0.18)
    float mouse_deadzone_px = 1.5f;        // Suppress micro-jitter in relative mouse mode
    float mouse_full_scale_px = 24.0f;     // Delta px for full analog strength
    float gamepad_deadzone = 0.15f;        // Scaled radial deadzone for analog sticks
    float touch_full_scale_norm = 0.08f;   // 8% of viewport min dimension = 100% thrust
    bool touch_relative_trackpad = true;   // True: trackpad delta anywhere; False: fixed-anchor stick
};

struct WorldForceInput {
    hb::math::Vec3 direction{0.0f, 0.0f, 0.0f};
    float magnitude = 0.0f;
    InputSourceKind source = InputSourceKind::None;
};

/**
 * Cross-platform InputMapper abstracting Desktop Keyboard (WASD + Arrows),
 * Relative Mouse Delta, Android Virtual Touch Trackpad / Stick, and SDL3 Gamepad
 * into a unified 2D control state and camera-relative 3D physics force vector.
 */
class InputMapper {
public:
    explicit InputMapper(const InputConfig& cfg = {});

    void set_config(const InputConfig& cfg) { config_ = cfg; }
    [[nodiscard]] const InputConfig& config() const { return config_; }

    /** Clears transient per-tick deltas (mouse motion, touch relative delta, edge buttons). */
    void begin_tick();
    void reset_all();

    // --- Hardware-agnostic feed methods (usable directly in headless unit tests) ---
    void set_keyboard_directions(bool up, bool down, bool left, bool right);
    void feed_mouse_delta(float dx_px, float dy_px);
    void feed_gamepad_axes(float raw_x_norm, float raw_y_norm);
    void feed_touch_down(int64_t finger_id, float norm_x, float norm_y);
    void feed_touch_motion(int64_t finger_id, float norm_x, float norm_y, float dx_norm, float dy_norm);
    void feed_touch_up(int64_t finger_id);
    void feed_touch_cancel(int64_t finger_id);
    void trigger_pause() { pause_edge_ = true; }
    void trigger_respawn() { respawn_edge_ = true; }
    void trigger_camera_toggle() { camera_toggle_edge_ = true; }

    /** Returns true if finger_id started inside a top-corner HUD control zone (RESET/CAM). */
    [[nodiscard]] bool is_touch_control_finger(int64_t finger_id) const;

#if defined(HAMSTERBALL_HAS_SDL3)
    /** Consumes an SDL3 keyboard/mouse/touch/gamepad event. Returns true if handled. */
    bool process_sdl_event(const SDL_Event& ev, bool mouse_captured = true);
    /** Polls connected SDL3 gamepad axes (call once per frame before sample()). */
    void poll_sdl_gamepad(SDL_Gamepad* gamepad);
#endif

    /** Arbitrates all active sources (strongest input wins, mirroring Board_GetInputForce3D). */
    [[nodiscard]] InputState2D sample() const;

    /**
     * Projects a 2D screen-space control vector into a 3D world-space force vector
     * aligned with the active camera basis and perpendicular to gravity_up.
     */
    [[nodiscard]] static WorldForceInput project_to_world_force(
        const InputState2D& state,
        const hb::math::Vec3& cam_right,
        const hb::math::Vec3& cam_forward,
        const hb::math::Vec3& gravity_up = {0.0f, 1.0f, 0.0f});

    /** Computes exact Board_GetInputForce3D mouse/touch force scale: sens * 0.16 + 0.10. */
    [[nodiscard]] float mouse_force_scale() const;

private:
    enum class TouchZone : uint8_t { Trackpad = 0, ResetCorner, CameraCorner };

    struct TrackedFinger {
        bool active = false;
        int64_t id = -1;
        float start_x = 0.0f;
        float start_y = 0.0f;
        float max_travel = 0.0f;
        TouchZone zone = TouchZone::Trackpad;
    };

    static constexpr size_t kMaxTrackedFingers = 8;

    InputConfig config_{};

    // Keyboard directional latches
    bool key_up_ = false;
    bool key_down_ = false;
    bool key_left_ = false;
    bool key_right_ = false;

    // Accumulated relative mouse motion for current tick
    float mouse_dx_ = 0.0f;
    float mouse_dy_ = 0.0f;

    // Gamepad stick ([-1, 1] pre-deadzone)
    float pad_x_ = 0.0f;
    float pad_y_ = 0.0f;

    // Active touch finger state (Android trackpad / virtual stick)
    bool touch_active_ = false;
    int64_t active_finger_ = -1;
    float touch_anchor_x_ = 0.0f;
    float touch_anchor_y_ = 0.0f;
    float touch_cur_x_ = 0.0f;
    float touch_cur_y_ = 0.0f;
    float touch_dx_ = 0.0f;
    float touch_dy_ = 0.0f;

    TrackedFinger fingers_[kMaxTrackedFingers]{};
    int gesture_max_fingers_ = 0;
    bool gesture_any_drag_ = false;

    bool pause_edge_ = false;
    bool respawn_edge_ = false;
    bool camera_toggle_edge_ = false;
};

}  // namespace hb::input

#ifndef SCRCPY_DEX_KEYMAPPER_ENGINE_H
#define SCRCPY_DEX_KEYMAPPER_ENGINE_H

// Keymapper state machine adapted from barry-ran/QtScrcpy (Apache-2.0).

#include "keymap_types.h"
#include "touch_pool.h"

#include <SDL3/SDL.h>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace dex_km {

class KeymapperEngine {
public:
    static KeymapperEngine &instance();

    void init(SDL_Window *window, struct sc_controller *controller);
    void set_frame_size(struct sc_size frame_size);
    void set_orientation(enum sc_orientation orientation);
    void set_video_rect(const SDL_FRect &rect);
    void destroy();

    bool enabled() const { return enabled_; }
    void set_enabled(bool on);

    bool paused() const { return paused_; }
    void set_paused(bool paused);

    bool user_paused() const { return user_paused_; }
    void set_user_paused(bool paused);
    void toggle_user_paused();

    void release_all_inputs();

    bool mouse_locked() const { return mouse_locked_; }
    void set_mouse_locked(bool locked);

    KeyMapProfile &profile() { return profile_; }
    const KeyMapProfile &profile() const { return profile_; }
    void set_profile(const KeyMapProfile &p);

    bool process_event(const SDL_Event &event);
    void tick();

    // Live HUD state queries
    bool is_node_active(size_t node_idx) const;
    bool get_steer_offset(size_t node_idx, float &dx, float &dy) const;
    bool has_active_tasks() const;
    bool needs_fast_tick() const;

private:
    KeymapperEngine() = default;

    bool matches_binding(const KeyBinding &b, SDL_Keycode key) const;
    bool matches_mouse(const KeyBinding &b, uint8_t button) const;
    bool has_node_binding(SDL_Keycode key) const;

    bool handle_key(SDL_Keycode key, bool down, bool repeat);
    bool handle_mouse_button(uint8_t button, bool down);
    bool handle_mouse_motion(float xrel, float yrel);
    bool handle_gamepad_axis(uint8_t axis, int16_t value);
    bool handle_gamepad_button(uint8_t button, bool down);
    void update_gamepad_steer();
    bool trigger_node_action(size_t idx, bool down, bool repeat, bool is_mouse_evt, uint8_t mouse_btn);
    void release_click_node(size_t idx);
    void update_moba_skill_aim(size_t idx);
    NormPos compute_moba_aim_target(const KeyMapNode &node) const;

    void update_steer_wheel(size_t idx);
    void ensure_mouse_look_down();
    void flush_mouse_look(uint64_t now_ms);
    void release_mouse_look();
    bool has_active_mouse_click() const;

    struct SteerState {
        bool up = false;
        bool down = false;
        bool left = false;
        bool right = false;
        uint64_t pointer_id = 0;
        float cur_dx = 0.0f;
        float cur_dy = 0.0f;
    };

    struct DragTask {
        uint64_t pointer_id = 0;
        NormPos start;
        NormPos end;
        uint64_t start_ms = 0;
        uint64_t duration_ms = 120;
    };

    struct MultiTapTask {
        std::vector<ClickMultiItem> items;
        size_t next_idx = 0;
        uint64_t step_base_ms = 0;
        uint64_t active_pid = 0;
        uint64_t up_at_ms = 0;
        NormPos active_pos;
    };

    struct PulseTapTask {
        uint64_t pointer_id = 0;
        NormPos pos;
        uint64_t up_at_ms = 0;
    };

    SDL_Window *window_ = nullptr;
    struct sc_controller *controller_ = nullptr;
    struct sc_size frame_size_ = {0, 0};
    enum sc_orientation orientation_ = SC_ORIENTATION_0;
    SDL_FRect video_rect_ = {0, 0, 0, 0};
    NormPos last_mouse_norm_ = {0.5f, 0.5f};

    bool enabled_ = false;
    bool paused_ = false;
    bool user_paused_ = false;
    bool mouse_locked_ = false;

    KeyMapProfile profile_;
    TouchPool pool_;

    // Node index -> active pointer_id (for KMT_CLICK)
    std::unordered_map<size_t, uint64_t> active_clicks_;
    // Node index -> active pointer_id & last aimed pos (for KMT_MOBA_SKILL)
    struct MobaActive {
        uint64_t pointer_id = 0;
        NormPos last_pos = {0.5f, 0.5f};
    };
    std::unordered_map<size_t, MobaActive> active_moba_;
    // Node index -> steer wheel state
    std::unordered_map<size_t, SteerState> steer_states_;

    // Mouse-look state (always-on primary camera finger during Aim Lock, ~250Hz coalesced)
    uint64_t mouse_look_pid_ = 0;
    NormPos mouse_look_pos_ = {0.57f, 0.5f};
    float pending_look_dx_ = 0.0f;
    float pending_look_dy_ = 0.0f;
    uint64_t last_look_flush_ms_ = 0;
    uint64_t last_look_input_ms_ = 0;
    uint64_t look_recenter_at_ms_ = 0;
    uint64_t look_avoid_pid_ = 0;
    bool small_eyes_active_ = false;

    // Active right-side fire finger dragged directly during Aim Lock (Free Fire / FPS drag-headshot)
    uint64_t drag_fire_pid_ = 0;
    NormPos drag_fire_pos_ = {0.5f, 0.5f};

    std::vector<DragTask> drag_tasks_;
    std::vector<MultiTapTask> multi_tasks_;
    std::vector<PulseTapTask> pulse_tasks_;

    // Physical Gamepad (SDL3 SDL_Gamepad) -> Touch state
    std::unordered_map<SDL_JoystickID, SDL_Gamepad *> gamepads_;
    float gp_left_x_ = 0.0f;
    float gp_left_y_ = 0.0f;
    float gp_right_x_ = 0.0f;
    float gp_right_y_ = 0.0f;
    bool gp_lt_down_ = false;
    bool gp_rt_down_ = false;
    uint64_t gp_steer_pid_ = 0;
    NormPos gp_steer_pos_ = {0.2f, 0.7f};
    uint64_t last_gp_look_ms_ = 0;
};

} // namespace dex_km

#endif

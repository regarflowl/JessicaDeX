// Keymapper state machine adapted from barry-ran/QtScrcpy (Apache-2.0).

#include "keymapper_engine.h"
#include "keymapper_c.h"
#include "qt_key_map.h"

#include <algorithm>
#include <cmath>

namespace dex_km {

namespace {

static SDL_Keycode normalize_key(SDL_Keycode key) {
    if (key == SDLK_RSHIFT) return SDLK_LSHIFT;
    if (key == SDLK_RCTRL) return SDLK_LCTRL;
    if (key == SDLK_RALT) return SDLK_LALT;
    return key;
}

static SDL_Keycode resolve_event_key(const SDL_KeyboardEvent &kev) {
    // Fallback to physical US scancode for non-Latin keyboard layouts (e.g. Cyrillic/Arabic)
    if (kev.key >= 0x80 && kev.key < 0x40000000u) {
        SDL_Keycode us = scancode_to_us_keycode(kev.scancode);
        if (us != SDLK_UNKNOWN) {
            return us;
        }
    }
    return kev.key;
}

} // namespace

KeymapperEngine &KeymapperEngine::instance() {
    static KeymapperEngine eng;
    return eng;
}

void KeymapperEngine::init(SDL_Window *window, struct sc_controller *controller) {
    window_ = window;
    controller_ = controller;
    SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_MODE_CENTER, "1");
    SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_SYSTEM_SCALE, "0");
    if (window_ && SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
        int count = 0;
        SDL_JoystickID *ids = SDL_GetGamepads(&count);
        if (ids) {
            for (int i = 0; i < count; ++i) {
                SDL_Gamepad *gp = SDL_OpenGamepad(ids[i]);
                if (gp) {
                    gamepads_[ids[i]] = gp;
                }
            }
            SDL_free(ids);
        }
    }
    release_all_inputs();
}

void KeymapperEngine::set_frame_size(struct sc_size frame_size) {
    if (frame_size_.width != 0 &&
        (frame_size_.width != frame_size.width || frame_size_.height != frame_size.height)) {
        // Release active touches using the previous frame dimensions before switching
        release_all_inputs();
    }
    frame_size_ = frame_size;
}

void KeymapperEngine::set_orientation(enum sc_orientation orientation) {
    if (orientation_ != orientation) {
        release_all_inputs();
        orientation_ = orientation;
    }
}

void KeymapperEngine::set_video_rect(const SDL_FRect &rect) {
    video_rect_ = rect;
}

void KeymapperEngine::destroy() {
    release_all_inputs();
    for (auto &kv : gamepads_) {
        if (kv.second) {
            SDL_CloseGamepad(kv.second);
        }
    }
    gamepads_.clear();
    window_ = nullptr;
    controller_ = nullptr;
}

void KeymapperEngine::set_enabled(bool on) {
    if (enabled_ == on) return;
    if (!on) {
        release_all_inputs();
    }
    user_paused_ = false;
    enabled_ = on;
}

void KeymapperEngine::set_paused(bool paused) {
    if (paused_ == paused) return;
    if (paused) {
        release_all_inputs();
    }
    paused_ = paused;
}

void KeymapperEngine::set_user_paused(bool paused) {
    if (user_paused_ == paused) return;
    if (paused) {
        release_all_inputs();
    }
    user_paused_ = paused;
}

void KeymapperEngine::toggle_user_paused() {
    set_user_paused(!user_paused_);
}

bool KeymapperEngine::has_active_mouse_click() const {
    for (const auto &kv : active_clicks_) {
        if (kv.first < profile_.nodes.size() && profile_.nodes[kv.first].key.is_mouse()) {
            return true;
        }
    }
    return false;
}

void KeymapperEngine::ensure_mouse_look_down() {
    if (!mouse_locked_ || !controller_ || mouse_look_pid_ != 0) return;
    const auto &mm = profile_.mouse_move_map;
    if (!mm.enabled || frame_size_.width == 0 || frame_size_.height == 0) return;

    NormPos anchor = (small_eyes_active_ && mm.small_eyes.enabled) ? mm.small_eyes.pos : mm.start_pos;
    anchor.x = std::clamp(anchor.x, 0.08f, 0.92f);
    anchor.y = std::clamp(anchor.y, 0.08f, 0.92f);
    mouse_look_pid_ = look_avoid_pid_ ? pool_.alloc_different(look_avoid_pid_) : pool_.alloc();
    look_avoid_pid_ = 0;
    if (mouse_look_pid_ == 0) return;
    mouse_look_pos_ = anchor;
    pool_.send_touch(controller_, AMOTION_EVENT_ACTION_DOWN, mouse_look_pid_,
                     mouse_look_pos_.x, mouse_look_pos_.y, frame_size_, 1.0f, orientation_);
}

void KeymapperEngine::release_mouse_look() {
    if (mouse_look_pid_ != 0) {
        pool_.send_touch(controller_, AMOTION_EVENT_ACTION_UP, mouse_look_pid_,
                         mouse_look_pos_.x, mouse_look_pos_.y, frame_size_, 0.0f, orientation_);
        pool_.release(mouse_look_pid_);
        mouse_look_pid_ = 0;
    }
    pending_look_dx_ = 0.0f;
    pending_look_dy_ = 0.0f;
    look_recenter_at_ms_ = 0;
    look_avoid_pid_ = 0;
}

void KeymapperEngine::set_mouse_locked(bool locked) {
    if (mouse_locked_ == locked) return;
    mouse_locked_ = locked;
    if (window_) {
        SDL_SetWindowRelativeMouseMode(window_, locked);
    }
    if (!locked) {
        small_eyes_active_ = false;
        release_mouse_look();
    } else {
        look_recenter_at_ms_ = 0;
    }
}

void KeymapperEngine::set_profile(const KeyMapProfile &p) {
    release_all_inputs();
    user_paused_ = false;
    profile_ = p;
}

void KeymapperEngine::release_all_inputs() {
    set_mouse_locked(false);
    drag_fire_pid_ = 0;
    active_clicks_.clear();
    active_moba_.clear();
    steer_states_.clear();
    drag_tasks_.clear();
    multi_tasks_.clear();
    pulse_tasks_.clear();
    if (controller_) {
        pool_.release_all(controller_, frame_size_, orientation_);
    } else {
        pool_.reset();
    }
}

bool KeymapperEngine::matches_binding(const KeyBinding &b, SDL_Keycode key) const {
    return !b.is_mouse() && b.keycode != SDLK_UNKNOWN && normalize_key(key) == normalize_key(b.keycode);
}

bool KeymapperEngine::matches_mouse(const KeyBinding &b, uint8_t button) const {
    return b.is_mouse() && b.mouse_button == button;
}

bool KeymapperEngine::has_node_binding(SDL_Keycode key) const {
    if (profile_.mouse_move_map.enabled &&
        profile_.mouse_move_map.small_eyes.enabled &&
        matches_binding(profile_.mouse_move_map.small_eyes.key, key)) {
        return true;
    }
    for (const auto &node : profile_.nodes) {
        if (node.type == NodeType::SteerWheel) {
            if (matches_binding(node.up_key, key) ||
                matches_binding(node.down_key, key) ||
                matches_binding(node.left_key, key) ||
                matches_binding(node.right_key, key)) {
                return true;
            }
        } else if (matches_binding(node.key, key)) {
            return true;
        }
    }
    return false;
}

bool KeymapperEngine::process_event(const SDL_Event &event) {
    if (event.type == SDL_EVENT_GAMEPAD_ADDED) {
        if (window_ && gamepads_.find(event.gdevice.which) == gamepads_.end()) {
            SDL_Gamepad *gp = SDL_OpenGamepad(event.gdevice.which);
            if (gp) gamepads_[event.gdevice.which] = gp;
        }
        return false;
    }
    if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
        auto it = gamepads_.find(event.gdevice.which);
        if (it != gamepads_.end()) {
            if (it->second) SDL_CloseGamepad(it->second);
            gamepads_.erase(it);
        }
        return false;
    }
    if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
        if (enabled_) {
            release_all_inputs();
        }
        return false;
    }

    if (!enabled_ || paused_ || !controller_) {
        return false;
    }

    // Chat-suspend hotkey: Ctrl+<switchKey>, or bare F1 when F1 is not bound by the profile
    if (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) {
        SDL_Keycode rkey = resolve_event_key(event.key);
        bool ctrl_held = (event.key.mod & SDL_KMOD_CTRL) != 0;
        bool is_ctrl_switch = ctrl_held && matches_binding(profile_.switch_key, rkey);
        bool is_f1_toggle = (!ctrl_held && rkey == SDLK_F1 &&
                             !has_node_binding(SDLK_F1) &&
                             !matches_binding(profile_.switch_key, SDLK_F1));
        if (is_ctrl_switch || is_f1_toggle) {
            if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
                toggle_user_paused();
            }
            return true;
        }
    }

    if (user_paused_) {
        return false;
    }

    switch (event.type) {
        case SDL_EVENT_KEY_DOWN: {
            bool consumed = handle_key(resolve_event_key(event.key), true, event.key.repeat);
            // Block Alt+<key> scrcpy shortcuts (Alt+F/O/H/B) while Aim Lock or Free-Look is active
            if (!consumed && (mouse_locked_ || small_eyes_active_) && (event.key.mod & SDL_KMOD_ALT) != 0) {
                return true;
            }
            return consumed;
        }
        case SDL_EVENT_KEY_UP: {
            bool consumed = handle_key(resolve_event_key(event.key), false, false);
            if (!consumed && (mouse_locked_ || small_eyes_active_) && (event.key.mod & SDL_KMOD_ALT) != 0) {
                return true;
            }
            return consumed;
        }
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            return handle_mouse_button(event.button.button, true);
        case SDL_EVENT_MOUSE_BUTTON_UP:
            return handle_mouse_button(event.button.button, false);
        case SDL_EVENT_MOUSE_MOTION:
            if (video_rect_.w > 1.0f && video_rect_.h > 1.0f) {
                last_mouse_norm_.x = std::clamp((event.motion.x - video_rect_.x) / video_rect_.w, 0.0f, 1.0f);
                last_mouse_norm_.y = std::clamp((event.motion.y - video_rect_.y) / video_rect_.h, 0.0f, 1.0f);
            }
            if (!mouse_locked_ && !active_moba_.empty()) {
                for (const auto &kv : active_moba_) {
                    update_moba_skill_aim(kv.first);
                }
            }
            if (mouse_locked_ && profile_.mouse_move_map.enabled) {
                return handle_mouse_motion(event.motion.xrel, event.motion.yrel);
            }
            return false;
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            return handle_gamepad_axis(event.gaxis.axis, event.gaxis.value);
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            return handle_gamepad_button(event.gbutton.button, true);
        case SDL_EVENT_GAMEPAD_BUTTON_UP:
            return handle_gamepad_button(event.gbutton.button, false);
        default:
            return false;
    }
}

bool KeymapperEngine::handle_gamepad_axis(uint8_t axis, int16_t value) {
    constexpr float kDeadzone = 0.18f;
    float norm = std::clamp(static_cast<float>(value) / 32767.0f, -1.0f, 1.0f);
    if (std::fabs(norm) < kDeadzone) {
        norm = 0.0f;
    }

    if (axis == SDL_GAMEPAD_AXIS_LEFTX) {
        gp_left_x_ = norm;
        update_gamepad_steer();
        return true;
    }
    if (axis == SDL_GAMEPAD_AXIS_LEFTY) {
        gp_left_y_ = norm;
        update_gamepad_steer();
        return true;
    }
    if (axis == SDL_GAMEPAD_AXIS_RIGHTX) {
        gp_right_x_ = norm;
        return profile_.mouse_move_map.enabled;
    }
    if (axis == SDL_GAMEPAD_AXIS_RIGHTY) {
        gp_right_y_ = norm;
        return profile_.mouse_move_map.enabled;
    }
    if (axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER || axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER) {
        bool is_rt = (axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
        bool &state = is_rt ? gp_rt_down_ : gp_lt_down_;
        bool down = (norm > 0.45f);
        if (down != state) {
            state = down;
            uint8_t btn = is_rt ? SDL_BUTTON_LEFT : SDL_BUTTON_RIGHT;
            bool consumed = false;
            for (size_t i = 0; i < profile_.nodes.size(); ++i) {
                if (matches_mouse(profile_.nodes[i].key, btn)) {
                    trigger_node_action(i, down, false, true, btn);
                    consumed = true;
                }
            }
            return consumed;
        }
        return false;
    }
    return false;
}

bool KeymapperEngine::handle_gamepad_button(uint8_t button, bool down) {
    SDL_Keycode mapped = SDLK_UNKNOWN;
    switch (button) {
        case SDL_GAMEPAD_BUTTON_SOUTH:          mapped = SDLK_SPACE; break;
        case SDL_GAMEPAD_BUTTON_EAST:           mapped = SDLK_C;     break;
        case SDL_GAMEPAD_BUTTON_WEST:           mapped = SDLK_R;     break;
        case SDL_GAMEPAD_BUTTON_NORTH:          mapped = SDLK_1;     break;
        case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:  mapped = SDLK_Q;     break;
        case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: mapped = SDLK_E;     break;
        case SDL_GAMEPAD_BUTTON_DPAD_UP:        mapped = SDLK_2;     break;
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN:      mapped = SDLK_4;     break;
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT:      mapped = SDLK_3;     break;
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:     mapped = SDLK_F;     break;
        case SDL_GAMEPAD_BUTTON_START:          mapped = SDLK_TAB;   break;
        default: break;
    }
    if (mapped == SDLK_UNKNOWN) {
        return false;
    }
    return handle_key(mapped, down, false);
}

void KeymapperEngine::update_gamepad_steer() {
    if (frame_size_.width == 0 || frame_size_.height == 0) return;
    const KeyMapNode *sw = nullptr;
    for (const auto &n : profile_.nodes) {
        if (n.type == NodeType::SteerWheel) {
            sw = &n;
            break;
        }
    }
    if (!sw) return;

    float mag = std::sqrt(gp_left_x_ * gp_left_x_ + gp_left_y_ * gp_left_y_);
    if (mag < 0.01f) {
        if (gp_steer_pid_ != 0) {
            pool_.send_touch(controller_, AMOTION_EVENT_ACTION_UP, gp_steer_pid_,
                             gp_steer_pos_.x, gp_steer_pos_.y, frame_size_, 0.0f, orientation_);
            pool_.release(gp_steer_pid_);
            gp_steer_pid_ = 0;
        }
        return;
    }

    float nx = gp_left_x_;
    float ny = gp_left_y_;
    if (mag > 1.0f) {
        nx /= mag;
        ny /= mag;
    }
    float ox = (nx < 0.0f) ? (nx * sw->left_offset) : (nx * sw->right_offset);
    float oy = (ny < 0.0f) ? (ny * sw->up_offset) : (ny * sw->down_offset);
    NormPos target = {
        std::clamp(sw->center_pos.x + ox, 0.01f, 0.99f),
        std::clamp(sw->center_pos.y + oy, 0.01f, 0.99f),
    };

    if (gp_steer_pid_ == 0) {
        gp_steer_pid_ = pool_.alloc();
        if (gp_steer_pid_ == 0) return;
        pool_.send_touch(controller_, AMOTION_EVENT_ACTION_DOWN, gp_steer_pid_,
                         sw->center_pos.x, sw->center_pos.y, frame_size_, 1.0f, orientation_);
    }
    gp_steer_pos_ = target;
    pool_.send_touch(controller_, AMOTION_EVENT_ACTION_MOVE, gp_steer_pid_,
                     target.x, target.y, frame_size_, 1.0f, orientation_);
}

void KeymapperEngine::release_click_node(size_t idx) {
    auto it = active_clicks_.find(idx);
    if (it == active_clicks_.end()) {
        return;
    }
    NormPos up_pos = (it->second == drag_fire_pid_) ? drag_fire_pos_ : profile_.nodes[idx].pos;
    if (it->second == drag_fire_pid_) {
        drag_fire_pid_ = 0;
    }
    pool_.send_touch(controller_, AMOTION_EVENT_ACTION_UP, it->second,
                     up_pos.x, up_pos.y, frame_size_, 0.0f, orientation_);
    pool_.release(it->second);
    active_clicks_.erase(it);
}

NormPos KeymapperEngine::compute_moba_aim_target(const KeyMapNode &node) const {
    float dx = last_mouse_norm_.x - 0.5f;
    float dy = last_mouse_norm_.y - 0.5f;
    float aspect = (frame_size_.height > 0)
        ? (static_cast<float>(frame_size_.width) / static_cast<float>(frame_size_.height))
        : 1.777f;
    // Correct aspect ratio so skill aim circle is isotropic in screen pixels
    float adx = dx * aspect;
    float ady = dy;
    float len = std::sqrt(adx * adx + ady * ady);
    float rx = node.skill_range;
    float ry = node.skill_range * aspect;
    if (len < 1e-4f) {
        return node.pos;
    }
    // Scale proportionally inside [0..0.45] radius from center, clamped to full skill_range
    float mag = std::min(1.0f, len / 0.45f);
    float ux = adx / len;
    float uy = ady / len;
    return NormPos{
        std::clamp(node.pos.x + ux * rx * mag, 0.01f, 0.99f),
        std::clamp(node.pos.y + uy * ry * mag, 0.01f, 0.99f),
    };
}

void KeymapperEngine::update_moba_skill_aim(size_t idx) {
    auto it = active_moba_.find(idx);
    if (it == active_moba_.end() || idx >= profile_.nodes.size()) {
        return;
    }
    NormPos target = compute_moba_aim_target(profile_.nodes[idx]);
    it->second.last_pos = target;
    pool_.send_touch(controller_, AMOTION_EVENT_ACTION_MOVE, it->second.pointer_id,
                     target.x, target.y, frame_size_, 1.0f, orientation_);
}

bool KeymapperEngine::trigger_node_action(size_t idx, bool down, bool repeat,
                                          bool is_mouse_evt, uint8_t mouse_btn) {
    if (repeat) return true;
    const auto &node = profile_.nodes[idx];

    if (node.type == NodeType::Click) {
        if (down) {
            if (active_clicks_.find(idx) == active_clicks_.end()) {
                bool use_drag_fire = false;
                if (is_mouse_evt && mouse_locked_ && profile_.mouse_move_map.enabled) {
                    if (node.has_drag_fire) {
                        use_drag_fire = node.drag_fire;
                    } else {
                        use_drag_fire = (mouse_btn == SDL_BUTTON_LEFT && node.pos.x >= 0.5f);
                    }
                }
                if (use_drag_fire) {
                    // Lift separate camera finger so drag-fire owns camera drag
                    release_mouse_look();
                }
                uint64_t pid = pool_.alloc();
                if (pid != 0) {
                    active_clicks_[idx] = pid;
                    pool_.send_touch(controller_, AMOTION_EVENT_ACTION_DOWN, pid,
                                     node.pos.x, node.pos.y, frame_size_, 1.0f, orientation_);
                    if (use_drag_fire) {
                        drag_fire_pid_ = pid;
                        drag_fire_pos_ = node.pos;
                    }
                }
            }
            if (node.switch_map && mouse_locked_) {
                set_mouse_locked(false);
            }
        } else {
            release_click_node(idx);
        }
    } else if (node.type == NodeType::ClickTwice) {
        // Hold-to-toggle (tap on press AND tap on release) with >=25ms hold so games register it
        uint64_t pid = pool_.alloc();
        if (pid != 0) {
            pool_.send_touch(controller_, AMOTION_EVENT_ACTION_DOWN, pid,
                             node.pos.x, node.pos.y, frame_size_, 1.0f, orientation_);
            PulseTapTask task;
            task.pointer_id = pid;
            task.pos = node.pos;
            task.up_at_ms = SDL_GetTicks() + 25;
            pulse_tasks_.push_back(task);
        }
    } else if (node.type == NodeType::ClickMulti && down && !node.click_nodes.empty()) {
        MultiTapTask task;
        task.items = node.click_nodes;
        task.step_base_ms = SDL_GetTicks();
        multi_tasks_.push_back(std::move(task));
    } else if (node.type == NodeType::Drag && down) {
        uint64_t pid = pool_.alloc();
        if (pid != 0) {
            DragTask task;
            task.pointer_id = pid;
            task.start = node.start_pos;
            task.end = node.end_pos;
            task.start_ms = SDL_GetTicks();
            float spd = std::max(0.1f, node.drag_speed);
            task.duration_ms = static_cast<uint64_t>(std::clamp(160.0f / spd, 30.0f, 600.0f));
            pool_.send_touch(controller_, AMOTION_EVENT_ACTION_DOWN, pid,
                             task.start.x, task.start.y, frame_size_, 1.0f, orientation_);
            drag_tasks_.push_back(task);
        }
    } else if (node.type == NodeType::MobaSkill) {
        if (down) {
            if (active_moba_.find(idx) == active_moba_.end()) {
                uint64_t pid = pool_.alloc();
                if (pid != 0) {
                    NormPos target = compute_moba_aim_target(node);
                    active_moba_[idx] = MobaActive{pid, target};
                    pool_.send_touch(controller_, AMOTION_EVENT_ACTION_DOWN, pid,
                                     node.pos.x, node.pos.y, frame_size_, 1.0f, orientation_);
                    pool_.send_touch(controller_, AMOTION_EVENT_ACTION_MOVE, pid,
                                     target.x, target.y, frame_size_, 1.0f, orientation_);
                }
            }
        } else {
            auto it = active_moba_.find(idx);
            if (it != active_moba_.end()) {
                pool_.send_touch(controller_, AMOTION_EVENT_ACTION_UP, it->second.pointer_id,
                                 it->second.last_pos.x, it->second.last_pos.y,
                                 frame_size_, 0.0f, orientation_);
                pool_.release(it->second.pointer_id);
                active_moba_.erase(it);
            }
        }
    }
    return true;
}

bool KeymapperEngine::handle_key(SDL_Keycode key, bool down, bool repeat) {
    // Toggle FPS mouse lock via switchKey
    if (matches_binding(profile_.switch_key, key)) {
        if (down && !repeat && profile_.mouse_move_map.enabled) {
            set_mouse_locked(!mouse_locked_);
        }
        return true;
    }

    // Escape always releases mouse lock safely
    if (key == SDLK_ESCAPE && down && mouse_locked_) {
        set_mouse_locked(false);
        return true;
    }

    // Free-look (smallEyes) hold key
    if (mouse_locked_ && profile_.mouse_move_map.enabled &&
        profile_.mouse_move_map.small_eyes.enabled &&
        matches_binding(profile_.mouse_move_map.small_eyes.key, key)) {
        if (!repeat && small_eyes_active_ != down) {
            release_mouse_look();
            small_eyes_active_ = down;
        }
        return true;
    }

    bool consumed = false;
    for (size_t i = 0; i < profile_.nodes.size(); ++i) {
        const auto &node = profile_.nodes[i];
        if (node.type == NodeType::SteerWheel) {
            bool hit = false;
            auto &st = steer_states_[i];
            if (matches_binding(node.up_key, key))    { st.up = down; hit = true; }
            if (matches_binding(node.down_key, key))  { st.down = down; hit = true; }
            if (matches_binding(node.left_key, key))  { st.left = down; hit = true; }
            if (matches_binding(node.right_key, key)) { st.right = down; hit = true; }
            if (hit) {
                if (!repeat) {
                    update_steer_wheel(i);
                }
                consumed = true;
            }
            continue;
        }

        if (!matches_binding(node.key, key)) {
            continue;
        }
        consumed = true;
        trigger_node_action(i, down, repeat, false, 0);
    }
    return consumed;
}

bool KeymapperEngine::handle_mouse_button(uint8_t button, bool down) {
    // Always process button releases for active clicks/steer so fingers never stick down
    if (!mouse_locked_) {
        if (!down) {
            for (size_t i = 0; i < profile_.nodes.size(); ++i) {
                const auto &node = profile_.nodes[i];
                if (node.type == NodeType::SteerWheel) {
                    auto it = steer_states_.find(i);
                    if (it != steer_states_.end()) {
                        bool hit = false;
                        if (matches_mouse(node.up_key, button))    { it->second.up = false; hit = true; }
                        if (matches_mouse(node.down_key, button))  { it->second.down = false; hit = true; }
                        if (matches_mouse(node.left_key, button))  { it->second.left = false; hit = true; }
                        if (matches_mouse(node.right_key, button)) { it->second.right = false; hit = true; }
                        if (hit) update_steer_wheel(i);
                    }
                } else if (node.type == NodeType::Click && matches_mouse(node.key, button)) {
                    release_click_node(i);
                }
            }
        }
        return false;
    }

    if (matches_mouse(profile_.switch_key, button)) {
        if (down) {
            set_mouse_locked(!mouse_locked_);
        }
        return true;
    }

    if (profile_.mouse_move_map.enabled &&
        profile_.mouse_move_map.small_eyes.enabled &&
        matches_mouse(profile_.mouse_move_map.small_eyes.key, button)) {
        if (small_eyes_active_ != down) {
            release_mouse_look();
            small_eyes_active_ = down;
        }
        return true;
    }

    bool consumed = false;
    for (size_t i = 0; i < profile_.nodes.size(); ++i) {
        const auto &node = profile_.nodes[i];
        if (node.type == NodeType::SteerWheel) {
            bool hit = false;
            auto &st = steer_states_[i];
            if (matches_mouse(node.up_key, button))    { st.up = down; hit = true; }
            if (matches_mouse(node.down_key, button))  { st.down = down; hit = true; }
            if (matches_mouse(node.left_key, button))  { st.left = down; hit = true; }
            if (matches_mouse(node.right_key, button)) { st.right = down; hit = true; }
            if (hit) {
                update_steer_wheel(i);
                consumed = true;
            }
            continue;
        }
        if (!matches_mouse(node.key, button)) {
            continue;
        }
        consumed = true;
        trigger_node_action(i, down, false, true, button);
    }
    return consumed || mouse_locked_;
}

bool KeymapperEngine::handle_mouse_motion(float xrel, float yrel) {
    const auto &mm = profile_.mouse_move_map;
    if (!mm.enabled || frame_size_.width == 0 || frame_size_.height == 0) {
        return false;
    }

    pending_look_dx_ += (xrel * mm.speed_ratio_x) / static_cast<float>(frame_size_.width);
    pending_look_dy_ += (yrel * mm.speed_ratio_y) / static_cast<float>(frame_size_.height);

    uint64_t now = SDL_GetTicks();
    last_look_input_ms_ = now;
    if (now - last_look_flush_ms_ >= 4) {
        flush_mouse_look(now);
    }
    return true;
}

void KeymapperEngine::flush_mouse_look(uint64_t now_ms) {
    if (look_recenter_at_ms_ != 0) {
        if (now_ms < look_recenter_at_ms_) {
            return; // wait for clean 8ms gap between UP and DOWN
        }
        look_recenter_at_ms_ = 0;
        ensure_mouse_look_down();
    }

    if (std::fabs(pending_look_dx_) < 1e-6f && std::fabs(pending_look_dy_) < 1e-6f) {
        return;
    }
    const auto &mm = profile_.mouse_move_map;
    if (!mm.enabled || !mouse_locked_ || frame_size_.width == 0 || frame_size_.height == 0) {
        pending_look_dx_ = 0.0f;
        pending_look_dy_ = 0.0f;
        return;
    }

    if (drag_fire_pid_ != 0) {
        float dx = std::clamp(pending_look_dx_, -0.25f, 0.25f);
        float dy = std::clamp(pending_look_dy_, -0.25f, 0.25f);
        pending_look_dx_ = 0.0f;
        pending_look_dy_ = 0.0f;
        last_look_flush_ms_ = now_ms;

        drag_fire_pos_.x = std::clamp(drag_fire_pos_.x + dx, 0.02f, 0.98f);
        drag_fire_pos_.y = std::clamp(drag_fire_pos_.y + dy, 0.02f, 0.98f);
        pool_.send_touch(controller_, AMOTION_EVENT_ACTION_MOVE, drag_fire_pid_,
                         drag_fire_pos_.x, drag_fire_pos_.y, frame_size_, 1.0f, orientation_);
        return;
    }

    if (mouse_look_pid_ == 0) {
        ensure_mouse_look_down();
        if (mouse_look_pid_ == 0) return;
    }

    float dx = std::clamp(pending_look_dx_, -0.25f, 0.25f);
    float dy = std::clamp(pending_look_dy_, -0.25f, 0.25f);
    pending_look_dx_ = 0.0f;
    pending_look_dy_ = 0.0f;
    last_look_flush_ms_ = now_ms;

    float nx = mouse_look_pos_.x + dx;
    float ny = mouse_look_pos_.y + dy;

    // Use full safe screen bounds [0.02..0.98] so an off-center startPos (e.g. x=0.85)
    // never gets trapped in constant edge resets while turning right/down.
    constexpr float lo = 0.02f;
    constexpr float hi = 0.98f;

    if (nx < lo || nx > hi || ny < lo || ny > hi) {
        look_avoid_pid_ = mouse_look_pid_;
        pool_.send_touch(controller_, AMOTION_EVENT_ACTION_UP, mouse_look_pid_,
                         std::clamp(mouse_look_pos_.x, 0.02f, 0.98f),
                         std::clamp(mouse_look_pos_.y, 0.02f, 0.98f),
                         frame_size_, 0.0f, orientation_);
        pool_.release(mouse_look_pid_);
        mouse_look_pid_ = 0;
        look_recenter_at_ms_ = now_ms + 8;
        // Preserve this step's delta to apply right after the fresh finger touches down
        pending_look_dx_ = dx;
        pending_look_dy_ = dy;
        return;
    }

    mouse_look_pos_.x = nx;
    mouse_look_pos_.y = ny;
    pool_.send_touch(controller_, AMOTION_EVENT_ACTION_MOVE, mouse_look_pid_,
                     mouse_look_pos_.x, mouse_look_pos_.y, frame_size_, 1.0f, orientation_);
}

void KeymapperEngine::update_steer_wheel(size_t idx) {
    const auto &node = profile_.nodes[idx];
    auto &st = steer_states_[idx];

    float vx = 0.0f;
    float vy = 0.0f;
    if (st.left)  vx -= node.left_offset;
    if (st.right) vx += node.right_offset;
    if (st.up)    vy -= node.up_offset;
    if (st.down)  vy += node.down_offset;

    bool any_dir = st.up || st.down || st.left || st.right;
    if (any_dir && (st.left || st.right) && (st.up || st.down)) {
        vx *= 0.70710678f;
        vy *= 0.70710678f;
    }
    st.cur_dx = vx;
    st.cur_dy = vy;

    if (any_dir) {
        if (st.pointer_id == 0) {
            st.pointer_id = pool_.alloc();
            if (st.pointer_id == 0) return;
            pool_.send_touch(controller_, AMOTION_EVENT_ACTION_DOWN, st.pointer_id,
                             node.center_pos.x, node.center_pos.y, frame_size_, 1.0f, orientation_);
        }
        pool_.send_touch(controller_, AMOTION_EVENT_ACTION_MOVE, st.pointer_id,
                         node.center_pos.x + vx, node.center_pos.y + vy, frame_size_, 1.0f, orientation_);
    } else if (st.pointer_id != 0) {
        pool_.send_touch(controller_, AMOTION_EVENT_ACTION_UP, st.pointer_id,
                         node.center_pos.x, node.center_pos.y, frame_size_, 0.0f, orientation_);
        pool_.release(st.pointer_id);
        st.pointer_id = 0;
    }
}

void KeymapperEngine::tick() {
    if (!enabled_ || paused_ || user_paused_ || !controller_) return;

    uint64_t now = SDL_GetTicks();

    // Flush coalesced mouse-look deltas (~250Hz) and release idle camera finger after 150ms
    // when NOT firing, so Android's lastTouchDown stays fresh and zombie pointers never accumulate.
    if (gp_steer_pid_ != 0 && controller_ && frame_size_.width > 0 && frame_size_.height > 0) {
        pool_.send_touch(controller_, AMOTION_EVENT_ACTION_UP, gp_steer_pid_,
                         gp_steer_pos_.x, gp_steer_pos_.y, frame_size_, 0.0f, orientation_);
        pool_.release(gp_steer_pid_);
    }
    gp_steer_pid_ = 0;
    gp_left_x_ = gp_left_y_ = 0.0f;
    gp_right_x_ = gp_right_y_ = 0.0f;
    gp_lt_down_ = gp_rt_down_ = false;
    last_gp_look_ms_ = 0;

    if (mouse_locked_) {
        if (look_recenter_at_ms_ != 0 && now >= look_recenter_at_ms_) {
            look_recenter_at_ms_ = 0;
            ensure_mouse_look_down();
            flush_mouse_look(now);
        } else if (now - last_look_flush_ms_ >= 4) {
            flush_mouse_look(now);
        }

        if (mouse_look_pid_ != 0 && !small_eyes_active_ && !has_active_mouse_click() &&
            (now - last_look_input_ms_ >= 150)) {
            release_mouse_look();
        }
    }

    // Continuous Right-Stick camera look (physical gamepad)
    if (profile_.mouse_move_map.enabled &&
        (std::fabs(gp_right_x_) > 0.01f || std::fabs(gp_right_y_) > 0.01f)) {
        if (last_gp_look_ms_ == 0 || now - last_gp_look_ms_ >= 8) {
            float dt_scale = last_gp_look_ms_ == 0 ? 1.0f
                : std::clamp(static_cast<float>(now - last_gp_look_ms_) / 16.0f, 0.25f, 2.0f);
            last_gp_look_ms_ = now;
            if (!mouse_locked_) {
                mouse_locked_ = true;
            }
            handle_mouse_motion(gp_right_x_ * 14.0f * dt_scale, gp_right_y_ * 14.0f * dt_scale);
        }
    } else {
        last_gp_look_ms_ = 0;
    }

    // Update active drags
    for (auto it = drag_tasks_.begin(); it != drag_tasks_.end();) {
        float t = static_cast<float>(now - it->start_ms) / static_cast<float>(it->duration_ms);
        if (t >= 1.0f) {
            pool_.send_touch(controller_, AMOTION_EVENT_ACTION_MOVE, it->pointer_id,
                             it->end.x, it->end.y, frame_size_, 1.0f, orientation_);
            pool_.send_touch(controller_, AMOTION_EVENT_ACTION_UP, it->pointer_id,
                             it->end.x, it->end.y, frame_size_, 0.0f, orientation_);
            pool_.release(it->pointer_id);
            it = drag_tasks_.erase(it);
        } else {
            float x = it->start.x + (it->end.x - it->start.x) * t;
            float y = it->start.y + (it->end.y - it->start.y) * t;
            pool_.send_touch(controller_, AMOTION_EVENT_ACTION_MOVE, it->pointer_id,
                             x, y, frame_size_, 1.0f, orientation_);
            ++it;
        }
    }

    // Update pulse taps (ClickTwice min hold >=25ms)
    for (auto it = pulse_tasks_.begin(); it != pulse_tasks_.end();) {
        if (now >= it->up_at_ms) {
            pool_.send_touch(controller_, AMOTION_EVENT_ACTION_UP, it->pointer_id,
                             it->pos.x, it->pos.y, frame_size_, 0.0f, orientation_);
            pool_.release(it->pointer_id);
            it = pulse_tasks_.erase(it);
        } else {
            ++it;
        }
    }

    // Update multi-tap sequences (sequential relative delay per step)
    for (auto it = multi_tasks_.begin(); it != multi_tasks_.end();) {
        if (it->active_pid != 0 && now >= it->up_at_ms) {
            pool_.send_touch(controller_, AMOTION_EVENT_ACTION_UP, it->active_pid,
                             it->active_pos.x, it->active_pos.y, frame_size_, 0.0f, orientation_);
            pool_.release(it->active_pid);
            it->active_pid = 0;
            it->step_base_ms = now;
        }
        if (it->active_pid == 0 && it->next_idx < it->items.size()) {
            const auto &item = it->items[it->next_idx];
            uint64_t delay = item.delay_ms > 0 ? static_cast<uint64_t>(item.delay_ms) : 0;
            if (now >= it->step_base_ms + delay) {
                uint64_t pid = pool_.alloc();
                if (pid != 0) {
                    it->active_pid = pid;
                    it->active_pos = item.pos;
                    it->up_at_ms = now + 25;
                    pool_.send_touch(controller_, AMOTION_EVENT_ACTION_DOWN, pid,
                                     item.pos.x, item.pos.y, frame_size_, 1.0f, orientation_);
                }
                ++it->next_idx;
            }
        }
        if (it->active_pid == 0 && it->next_idx >= it->items.size()) {
            it = multi_tasks_.erase(it);
        } else {
            ++it;
        }
    }
}

bool KeymapperEngine::is_node_active(size_t node_idx) const {
    if (active_clicks_.find(node_idx) != active_clicks_.end()) {
        return true;
    }
    if (active_moba_.find(node_idx) != active_moba_.end()) {
        return true;
    }
    auto it = steer_states_.find(node_idx);
    return it != steer_states_.end() && it->second.pointer_id != 0;
}

bool KeymapperEngine::get_steer_offset(size_t node_idx, float &dx, float &dy) const {
    auto it = steer_states_.find(node_idx);
    if (it != steer_states_.end() && it->second.pointer_id != 0) {
        dx = it->second.cur_dx;
        dy = it->second.cur_dy;
        return true;
    }
    dx = dy = 0.0f;
    return false;
}

bool KeymapperEngine::has_active_tasks() const {
    return !drag_tasks_.empty() || !multi_tasks_.empty() || !pulse_tasks_.empty() ||
           std::fabs(gp_right_x_) > 0.01f || std::fabs(gp_right_y_) > 0.01f;
}

bool KeymapperEngine::needs_fast_tick() const {
    return enabled_ && !paused_ && !user_paused_ && (mouse_locked_ || has_active_tasks());
}

} // namespace dex_km

extern "C" {

void sc_keymapper_init(SDL_Window *window, struct sc_controller *controller) {
    dex_km::KeymapperEngine::instance().init(window, controller);
}

void sc_keymapper_set_frame_size(struct sc_size frame_size) {
    dex_km::KeymapperEngine::instance().set_frame_size(frame_size);
}

void sc_keymapper_set_orientation(enum sc_orientation orientation) {
    dex_km::KeymapperEngine::instance().set_orientation(orientation);
}

void sc_keymapper_set_video_rect(const SDL_FRect *video_rect) {
    if (video_rect) {
        dex_km::KeymapperEngine::instance().set_video_rect(*video_rect);
    }
}

bool sc_keymapper_process_event(const SDL_Event *event) {
    if (!event) return false;
    return dex_km::KeymapperEngine::instance().process_event(*event);
}

void sc_keymapper_tick(void) {
    dex_km::KeymapperEngine::instance().tick();
}

bool sc_keymapper_needs_fast_tick(void) {
    return dex_km::KeymapperEngine::instance().needs_fast_tick();
}

void sc_keymapper_release_all(void) {
    dex_km::KeymapperEngine::instance().release_all_inputs();
}

void sc_keymapper_destroy(void) {
    dex_km::KeymapperEngine::instance().destroy();
}

}

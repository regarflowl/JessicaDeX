#ifndef SCRCPY_DEX_KEYMAP_TYPES_H
#define SCRCPY_DEX_KEYMAP_TYPES_H

#include <SDL3/SDL.h>
#include <cstdint>
#include <string>
#include <vector>

namespace dex_km {

struct NormPos {
    float x = 0.5f;
    float y = 0.5f;
};

struct KeyBinding {
    std::string qt_name;   // e.g. "Key_W", "Key_Space", "LeftButton"
    SDL_Keycode keycode = SDLK_UNKNOWN;
    uint8_t mouse_button = 0; // SDL_BUTTON_LEFT/RIGHT/MIDDLE/X1/X2 if mouse

    bool is_mouse() const { return mouse_button != 0; }
    bool is_valid() const { return mouse_button != 0 || keycode != SDLK_UNKNOWN; }
};

enum class NodeType {
    Click,      // KMT_CLICK
    ClickTwice, // KMT_CLICK_TWICE
    ClickMulti, // KMT_CLICK_MULTI
    SteerWheel, // KMT_STEER_WHEEL
    Drag,       // KMT_DRAG
    MobaSkill,  // KMT_MOBA_SKILL (directional smart-cast toward mouse cursor)
};

struct ClickMultiItem {
    int delay_ms = 0;
    NormPos pos;
};

struct KeyMapNode {
    NodeType type = NodeType::Click;
    std::string comment;

    // Click / ClickTwice / ClickMulti / Drag
    KeyBinding key;
    NormPos pos;
    bool switch_map = false;
    bool drag_fire = false;
    bool has_drag_fire = false;

    // ClickMulti
    std::vector<ClickMultiItem> click_nodes;

    // Drag
    NormPos start_pos;
    NormPos end_pos;
    float drag_speed = 1.0f;

    // MobaSkill (directional aim toward cursor)
    float skill_range = 0.14f;

    // SteerWheel (WASD joystick)
    NormPos center_pos;
    KeyBinding left_key;
    KeyBinding right_key;
    KeyBinding up_key;
    KeyBinding down_key;
    float left_offset = 0.1f;
    float right_offset = 0.1f;
    float up_offset = 0.1f;
    float down_offset = 0.1f;
};

struct SmallEyesConfig {
    bool enabled = false;
    KeyBinding key;
    NormPos pos;
};

struct MouseMoveMap {
    bool enabled = false;
    NormPos start_pos = {0.57f, 0.5f};
    float speed_ratio = 1.0f;
    float speed_ratio_x = 1.0f;
    float speed_ratio_y = 1.0f;
    SmallEyesConfig small_eyes;
};

struct KeyMapProfile {
    std::string name;
    std::string file_path;
    std::string package_name; // Optional Android package for auto-switch (e.g. com.mobile.legends)
    KeyBinding switch_key;
    MouseMoveMap mouse_move_map;
    std::vector<KeyMapNode> nodes;
};

struct UiConfig {
    bool show_overlay = true;
    float overlay_opacity = 0.65f;
    std::string active_profile;

    // Center crosshair overlay (Gaming Mode)
    bool show_crosshair = false;
    int crosshair_style = 0;     // 0=Plus, 1=Dot, 2=Circle+Dot, 3=Tactical, 4=Chevron
    float crosshair_size = 12.0f;
    int crosshair_color = 0;     // 0=Green, 1=Cyan, 2=Amber, 3=Red, 4=White

    // Persisted launcher preferences
    int launcher_mode = 0;       // 0 = Samsung DeX, 1 = Gaming
    int launcher_res_idx = 0;
    int launcher_fps_idx = 0;
    int launcher_br_idx = 0;
    int launcher_gaming_res_idx = 0; // 0=Native, 1=1920, 2=1600, 3=1280, 4=960, 5=Custom
    int launcher_gaming_fps_idx = 0;
    int launcher_gaming_br_idx = 1;
    std::string launcher_gaming_custom_size = "1600";
    bool launcher_audio = true;
    bool launcher_screen_off = true;      // legacy compat
    int launcher_dex_screen_mode = 2;     // 0 = On, 1 = Dim (AMOLED/No throttle), 2 = Off
    int launcher_gaming_screen_mode = 0;  // 0 = On, 1 = Dim (AMOLED/No throttle), 2 = Off
    std::string launcher_custom_display = "1920x1080/160";
    std::string last_wifi_addr;
    int language = 0;            // 0 = English, 1 = Bahasa Indonesia
    bool light_theme = false;    // false = Dark, true = Light
    int accent_palette = 0;      // 0=Amber, 1=Cobalt, 2=Emerald, 3=Crimson, 4=Violet
};

} // namespace dex_km

#endif

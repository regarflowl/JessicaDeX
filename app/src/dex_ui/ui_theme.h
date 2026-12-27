#pragma once

#include "imgui.h"
#include <SDL3/SDL.h>

#include <cstdint>
#include <unordered_map>

namespace dex_ui {

inline const char *tr(int lang, const char *en, const char *id) {
    return lang == 1 ? id : en;
}

extern bool g_launch_gaming_mode;

// Shared Design System Tokens (Primitive -> Semantic -> Component)
inline constexpr float kRadiusSm = 6.0f;
inline constexpr float kRadiusMd = 8.0f;
inline constexpr float kRadiusLg = 10.0f;
inline constexpr float kBtnHeight = 30.0f;
inline constexpr float kIconSize = 15.0f;

struct FontSet {
    ImFont *body = nullptr;
    ImFont *semibold = nullptr;
    ImFont *title = nullptr;
    ImFont *small = nullptr;
    ImFont *icons = nullptr;
};

struct AccentSpec {
    const char *name;
    ImVec4 base;
    ImVec4 hover;
    ImVec4 active;
};

inline constexpr AccentSpec kAccents[5] = {
    {"Amber",   {0.918f, 0.345f, 0.047f, 1.0f}, {0.976f, 0.451f, 0.086f, 1.0f}, {0.761f, 0.255f, 0.047f, 1.0f}},
    {"Cobalt",  {0.145f, 0.388f, 0.922f, 1.0f}, {0.231f, 0.510f, 0.965f, 1.0f}, {0.114f, 0.306f, 0.847f, 1.0f}},
    {"Emerald", {0.020f, 0.588f, 0.412f, 1.0f}, {0.063f, 0.725f, 0.506f, 1.0f}, {0.016f, 0.471f, 0.341f, 1.0f}},
    {"Crimson", {0.863f, 0.149f, 0.149f, 1.0f}, {0.937f, 0.267f, 0.267f, 1.0f}, {0.725f, 0.110f, 0.110f, 1.0f}},
    {"Violet",  {0.486f, 0.227f, 0.929f, 1.0f}, {0.545f, 0.361f, 0.965f, 1.0f}, {0.427f, 0.157f, 0.851f, 1.0f}},
};

struct ThemeColors {
    bool light = false;
    int accent_idx = 0;

    // Surfaces
    ImU32 canvas_bg = 0, rail_bg = 0, card_bg = 0, dev_card_bg = 0, ctrl_bg = 0, ctrl_hov = 0;
    ImU32 seg_track = 0, seg_sel = 0, seg_hov = 0, rail_sel = 0, rail_hov = 0;

    // Foregrounds & borders
    ImU32 text_pri = 0, text_sec = 0, text_muted = 0, icon_muted = 0;
    ImU32 card_rim = 0, divider = 0, top_hi = 0;
    ImU32 shadow_outer = 0, shadow_inner = 0, bevel_top = 0, bevel_bot = 0;

    // Accent & interactive states
    ImU32 accent = 0, accent_hov = 0, accent_act = 0;
    ImU32 accent_soft = 0, accent_ring = 0;
    ImU32 switch_off = 0, switch_off_bd = 0;

    // Semantic status colors (contrast-calibrated for Dark & Light themes)
    ImU32 success = 0, warning = 0, danger = 0;
    ImVec4 clear_col{}, title_vec{}, muted_vec{};
    ImVec4 success_vec{}, warning_vec{}, danger_vec{};
};

extern ThemeColors g_theme;

enum class VecIcon {
    Monitor, Gamepad, Collapse, Expand, Home, Back, Switcher,
    VolUp, VolDown, Camera, Power, Fullscreen, Keymap, Eye, Edit, Settings, Globe, Sun, Moon, Palette
};

float lerp_f(float a, float b, float t);
ImU32 lerp_col(ImU32 c0, ImU32 c1, float t);
float animate_id(std::unordered_map<ImGuiID, float> &map, ImGuiID id, float target, float speed = 15.0f);

void load_native_fonts(FontSet &out, float dpi_scale = 1.0f);
void sync_win_titlebar_theme(SDL_Window *win, bool light);
void apply_native_theme(bool light = false, int accent_idx = 0, SDL_Window *win = nullptr);

void draw_raised_box(ImDrawList *dl, ImVec2 p0, ImVec2 p1, ImU32 fill, float radius,
                     ImU32 border = 0, float elevation = 1.0f);
bool draw_native_switch(const char *id, bool *v, std::unordered_map<ImGuiID, float> &anims);
bool draw_segmented(const char *id_prefix, const char *const *items, int count,
                    int *current, float total_w, float height);
bool draw_action_button(const char *id, const char *label, ImVec2 size, bool primary,
                        ImFont *font, std::unordered_map<ImGuiID, float> &anims);
bool draw_icon_button(const char *id, VecIcon icon, ImVec2 size, ImFont *icon_font,
                      std::unordered_map<ImGuiID, float> &anims,
                      bool active = false, bool filled_idle = false,
                      const char *tooltip = nullptr, float icon_size = kIconSize);
void draw_status_badge(ImDrawList *dl, ImFont *font, ImVec2 pos, ImVec2 size,
                       const char *text, ImU32 text_col, ImU32 bg_col, ImU32 border_col = 0);

void draw_vec_icon(ImDrawList *dl, VecIcon icon, ImVec2 c, float s, ImU32 col);
void draw_icon(ImDrawList *dl, ImFont *icon_font, VecIcon icon, ImVec2 c, float size, ImU32 col);

} // namespace dex_ui

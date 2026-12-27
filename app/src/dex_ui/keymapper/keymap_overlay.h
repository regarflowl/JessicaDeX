#ifndef SCRCPY_DEX_KEYMAP_OVERLAY_H
#define SCRCPY_DEX_KEYMAP_OVERLAY_H

#include "keymap_types.h"
#include <SDL3/SDL.h>

namespace dex_km {

void render_keymap_overlay(const KeyMapProfile &profile,
                           const SDL_FRect &video_rect,
                           float opacity,
                           bool mouse_locked,
                           int accent_palette = 0,
                           bool user_paused = false,
                           int lang = 0);

void render_crosshair(const SDL_FRect &video_rect, const UiConfig &cfg);

// Shared SteerWheel visual radius in pixels (used by both Overlay and Editor)
float steer_wheel_radius_px(const KeyMapNode &n, const SDL_FRect &video_rect);

// Shared accent palette colors (0=Amber, 1=Cobalt, 2=Emerald, 3=Crimson, 4=Violet)
void get_accent_rgb(int palette_idx, uint8_t &r, uint8_t &g, uint8_t &b,
                    uint8_t &hr, uint8_t &hg, uint8_t &hb);

} // namespace dex_km

#endif

#ifndef SCRCPY_DEX_QT_KEY_MAP_H
#define SCRCPY_DEX_QT_KEY_MAP_H

#include "keymap_types.h"
#include <string>

namespace dex_km {

// Parse QtScrcpy key string (e.g. "Key_W", "Key_Space", "LeftButton") into KeyBinding
KeyBinding parse_qt_key(const std::string &qt_name);

// Convert SDL keycode / mouse button back to QtScrcpy key string
std::string sdl_key_to_qt(SDL_Keycode key);
std::string sdl_mouse_to_qt(uint8_t button);

// Short display label for HUD badges (e.g. "W", "Space", "LMB", "~")
std::string binding_label(const KeyBinding &b);

// Physical US scancode fallback for non-Latin keyboard layouts
SDL_Keycode scancode_to_us_keycode(SDL_Scancode sc);

} // namespace dex_km

#endif

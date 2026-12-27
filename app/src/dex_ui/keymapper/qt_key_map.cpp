#include "qt_key_map.h"

#include <cctype>
#include <unordered_map>

namespace dex_km {

namespace {

struct KeyEntry {
    const char *qt_name;
    SDL_Keycode sdl_key;
    const char *label;
};

static const KeyEntry kKeyTable[] = {
    {"Key_A", SDLK_A, "A"}, {"Key_B", SDLK_B, "B"}, {"Key_C", SDLK_C, "C"},
    {"Key_D", SDLK_D, "D"}, {"Key_E", SDLK_E, "E"}, {"Key_F", SDLK_F, "F"},
    {"Key_G", SDLK_G, "G"}, {"Key_H", SDLK_H, "H"}, {"Key_I", SDLK_I, "I"},
    {"Key_J", SDLK_J, "J"}, {"Key_K", SDLK_K, "K"}, {"Key_L", SDLK_L, "L"},
    {"Key_M", SDLK_M, "M"}, {"Key_N", SDLK_N, "N"}, {"Key_O", SDLK_O, "O"},
    {"Key_P", SDLK_P, "P"}, {"Key_Q", SDLK_Q, "Q"}, {"Key_R", SDLK_R, "R"},
    {"Key_S", SDLK_S, "S"}, {"Key_T", SDLK_T, "T"}, {"Key_U", SDLK_U, "U"},
    {"Key_V", SDLK_V, "V"}, {"Key_W", SDLK_W, "W"}, {"Key_X", SDLK_X, "X"},
    {"Key_Y", SDLK_Y, "Y"}, {"Key_Z", SDLK_Z, "Z"},

    {"Key_0", SDLK_0, "0"}, {"Key_1", SDLK_1, "1"}, {"Key_2", SDLK_2, "2"},
    {"Key_3", SDLK_3, "3"}, {"Key_4", SDLK_4, "4"}, {"Key_5", SDLK_5, "5"},
    {"Key_6", SDLK_6, "6"}, {"Key_7", SDLK_7, "7"}, {"Key_8", SDLK_8, "8"},
    {"Key_9", SDLK_9, "9"},

    {"Key_F1", SDLK_F1, "F1"}, {"Key_F2", SDLK_F2, "F2"},
    {"Key_F3", SDLK_F3, "F3"}, {"Key_F4", SDLK_F4, "F4"},
    {"Key_F5", SDLK_F5, "F5"}, {"Key_F6", SDLK_F6, "F6"},
    {"Key_F7", SDLK_F7, "F7"}, {"Key_F8", SDLK_F8, "F8"},
    {"Key_F9", SDLK_F9, "F9"}, {"Key_F10", SDLK_F10, "F10"},
    {"Key_F11", SDLK_F11, "F11"}, {"Key_F12", SDLK_F12, "F12"},

    {"Key_Space", SDLK_SPACE, "Space"},
    {"Key_Tab", SDLK_TAB, "Tab"},
    {"Key_Shift", SDLK_LSHIFT, "Shift"},
    {"Key_Control", SDLK_LCTRL, "Ctrl"},
    {"Key_Alt", SDLK_LALT, "Alt"},
    {"Key_CapsLock", SDLK_CAPSLOCK, "Caps"},
    {"Key_Escape", SDLK_ESCAPE, "Esc"},
    {"Key_Return", SDLK_RETURN, "Enter"},
    {"Key_Enter", SDLK_RETURN, "Enter"},
    {"Key_Backspace", SDLK_BACKSPACE, "Bksp"},
    {"Key_Delete", SDLK_DELETE, "Del"},
    {"Key_QuoteLeft", SDLK_GRAVE, "~"},
    {"Key_AsciiTilde", SDLK_GRAVE, "~"},
    {"Key_Minus", SDLK_MINUS, "-"},
    {"Key_Equal", SDLK_EQUALS, "="},
    {"Key_BracketLeft", SDLK_LEFTBRACKET, "["},
    {"Key_BracketRight", SDLK_RIGHTBRACKET, "]"},
    {"Key_Backslash", SDLK_BACKSLASH, "\\"},
    {"Key_Semicolon", SDLK_SEMICOLON, ";"},
    {"Key_Apostrophe", SDLK_APOSTROPHE, "'"},
    {"Key_Comma", SDLK_COMMA, ","},
    {"Key_Period", SDLK_PERIOD, "."},
    {"Key_Slash", SDLK_SLASH, "/"},
    {"Key_Up", SDLK_UP, "Up"},
    {"Key_Down", SDLK_DOWN, "Down"},
    {"Key_Left", SDLK_LEFT, "Left"},
    {"Key_Right", SDLK_RIGHT, "Right"},
    {"Key_Insert", SDLK_INSERT, "Ins"},
    {"Key_Home", SDLK_HOME, "Home"},
    {"Key_End", SDLK_END, "End"},
    {"Key_PageUp", SDLK_PAGEUP, "PgUp"},
    {"Key_PageDown", SDLK_PAGEDOWN, "PgDn"},

    {"Key_Num0", SDLK_KP_0, "Num0"},
    {"Key_Num1", SDLK_KP_1, "Num1"},
    {"Key_Num2", SDLK_KP_2, "Num2"},
    {"Key_Num3", SDLK_KP_3, "Num3"},
    {"Key_Num4", SDLK_KP_4, "Num4"},
    {"Key_Num5", SDLK_KP_5, "Num5"},
    {"Key_Num6", SDLK_KP_6, "Num6"},
    {"Key_Num7", SDLK_KP_7, "Num7"},
    {"Key_Num8", SDLK_KP_8, "Num8"},
    {"Key_Num9", SDLK_KP_9, "Num9"},
    {"Key_NumEnter", SDLK_KP_ENTER, "NumEnt"},
    {"Key_NumPlus", SDLK_KP_PLUS, "Num+"},
    {"Key_NumMinus", SDLK_KP_MINUS, "Num-"},
    {"Key_NumMultiply", SDLK_KP_MULTIPLY, "Num*"},
    {"Key_NumDivide", SDLK_KP_DIVIDE, "Num/"},
    {"Key_NumDecimal", SDLK_KP_PERIOD, "Num."},
};

} // namespace

KeyBinding parse_qt_key(const std::string &qt_name) {
    KeyBinding b;
    b.qt_name = qt_name;
    if (qt_name.empty()) {
        return b;
    }
    if (qt_name == "LeftButton" || qt_name == "Qt::LeftButton") {
        b.mouse_button = SDL_BUTTON_LEFT;
        return b;
    }
    if (qt_name == "RightButton" || qt_name == "Qt::RightButton") {
        b.mouse_button = SDL_BUTTON_RIGHT;
        return b;
    }
    if (qt_name == "MiddleButton" || qt_name == "MidButton") {
        b.mouse_button = SDL_BUTTON_MIDDLE;
        return b;
    }
    if (qt_name == "XButton1" || qt_name == "BackButton") {
        b.mouse_button = SDL_BUTTON_X1;
        return b;
    }
    if (qt_name == "XButton2" || qt_name == "ForwardButton") {
        b.mouse_button = SDL_BUTTON_X2;
        return b;
    }

    for (const auto &e : kKeyTable) {
        if (qt_name == e.qt_name) {
            b.keycode = e.sdl_key;
            return b;
        }
    }
    // Single-letter fallback
    if (qt_name.size() == 1) {
        char c = static_cast<char>(std::tolower(static_cast<unsigned char>(qt_name[0])));
        b.keycode = static_cast<SDL_Keycode>(c);
    }
    return b;
}

std::string sdl_key_to_qt(SDL_Keycode key) {
    if (key == SDLK_RSHIFT) key = SDLK_LSHIFT;
    if (key == SDLK_RCTRL) key = SDLK_LCTRL;
    if (key == SDLK_RALT) key = SDLK_LALT;
    for (const auto &e : kKeyTable) {
        if (e.sdl_key == key) {
            return e.qt_name;
        }
    }
    return "";
}

std::string sdl_mouse_to_qt(uint8_t button) {
    switch (button) {
        case SDL_BUTTON_LEFT:   return "LeftButton";
        case SDL_BUTTON_RIGHT:  return "RightButton";
        case SDL_BUTTON_MIDDLE: return "MiddleButton";
        case SDL_BUTTON_X1:     return "XButton1";
        case SDL_BUTTON_X2:     return "XButton2";
        default:                return "";
    }
}

std::string binding_label(const KeyBinding &b) {
    if (b.mouse_button != 0) {
        switch (b.mouse_button) {
            case SDL_BUTTON_LEFT:   return "LMB";
            case SDL_BUTTON_RIGHT:  return "RMB";
            case SDL_BUTTON_MIDDLE: return "MMB";
            case SDL_BUTTON_X1:     return "MB4";
            case SDL_BUTTON_X2:     return "MB5";
            default:                return "M?";
        }
    }
    if (b.keycode != SDLK_UNKNOWN) {
        for (const auto &e : kKeyTable) {
            if (e.sdl_key == b.keycode) {
                return e.label;
            }
        }
    }
    if (!b.qt_name.empty()) {
        if (b.qt_name.rfind("Key_", 0) == 0) {
            return b.qt_name.substr(4);
        }
        return b.qt_name;
    }
    return "?";
}

SDL_Keycode scancode_to_us_keycode(SDL_Scancode sc) {
    if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z) {
        return static_cast<SDL_Keycode>(SDLK_A + (sc - SDL_SCANCODE_A));
    }
    if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_9) {
        return static_cast<SDL_Keycode>(SDLK_1 + (sc - SDL_SCANCODE_1));
    }
    if (sc == SDL_SCANCODE_0) {
        return SDLK_0;
    }
    if (sc == SDL_SCANCODE_GRAVE) {
        return SDLK_GRAVE;
    }
    return SDLK_UNKNOWN;
}

} // namespace dex_km

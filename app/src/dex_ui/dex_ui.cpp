#include "dex_ui.h"
#include "keymapper/keymap_editor.h"
#include "keymapper/keymap_loader.h"
#include "keymapper/keymap_overlay.h"
#include "keymapper/keymapper_engine.h"

#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlrenderer3.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

extern "C" {
#include "android/keycodes.h"
#include "control_msg.h"
bool sc_controller_push_msg(struct sc_controller *controller,
                            const struct sc_control_msg *msg);
}

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace {

static constexpr int kSidebarWidth = 42;

static inline const char *tr(int lang, const char *en, const char *id) {
    return lang == 1 ? id : en;
}

// Persistent string buffers for options populated by the launcher
static std::string g_opt_serial;
static std::string g_opt_new_display;
static std::string g_opt_max_fps;
static bool g_launch_gaming_mode = false;
static bool g_return_to_launcher = false;

struct FontSet {
    ImFont *body = nullptr;
    ImFont *semibold = nullptr;
    ImFont *title = nullptr;
    ImFont *small = nullptr;
    ImFont *icons = nullptr;
};

struct UiState {
    bool initialized = false;
    SDL_Window *window = nullptr;
    SDL_Renderer *renderer = nullptr;
    struct sc_controller *controller = nullptr;
    bool dex_mode = false;
    bool show_sidebar = true;
    bool screen_power_on = false;
    bool sidebar_collapsed = false;
    bool layout_dirty = false;
    bool pending_toggle_fullscreen = false;
    bool pending_screenshot = false;
    bool in_render = false;
    bool ui_dirty = false;
    bool was_hovering_ui = false;
    int warmup_frames = 15;
    bool show_km_popover = false;
    bool show_settings_modal = false;

    FontSet fonts;
    std::unordered_map<ImGuiID, float> anim_state;

    std::string toast_msg;
    uint64_t toast_until_ms = 0;

    dex_km::UiConfig cfg;
    std::vector<std::string> profile_files;
    int selected_profile_idx = -1;
    dex_km::KeymapEditor editor;
};

static UiState g_ui;

// ---------------------------------------------------------------------------
// Restrained Native Desktop Utility Styling (Operate Mode)
// ---------------------------------------------------------------------------

static float lerp_f(float a, float b, float t) {
    return a + (b - a) * t;
}

static ImU32 lerp_col(ImU32 c0, ImU32 c1, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    ImVec4 a = ImGui::ColorConvertU32ToFloat4(c0);
    ImVec4 b = ImGui::ColorConvertU32ToFloat4(c1);
    return ImGui::ColorConvertFloat4ToU32(ImVec4(
        lerp_f(a.x, b.x, t), lerp_f(a.y, b.y, t),
        lerp_f(a.z, b.z, t), lerp_f(a.w, b.w, t)));
}

static float animate_id(std::unordered_map<ImGuiID, float> &map, ImGuiID id, float target, float speed = 15.0f) {
    float &val = map[id];
    float dt = std::clamp(ImGui::GetIO().DeltaTime * speed, 0.0f, 1.0f);
    val = lerp_f(val, target, dt > 0.0f ? dt : 1.0f);
    return val;
}

static void load_native_fonts(FontSet &out, float dpi_scale = 1.0f) {
    ImGuiIO &io = ImGui::GetIO();
    io.Fonts->Clear();

    ImFontConfig cfg;
    cfg.OversampleH = 2;
    cfg.OversampleV = 2;
    cfg.PixelSnapH = true;
    cfg.RasterizerDensity = std::clamp(dpi_scale, 1.0f, 3.0f);

    const char *reg_candidates[] = {
        "C:\\Windows\\Fonts\\SegUIVar.ttf",
        "C:\\Windows\\Fonts\\segoeui.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    };
    const char *semi_candidates[] = {
        "C:\\Windows\\Fonts\\seguisb.ttf",
        "C:\\Windows\\Fonts\\SegUIVar.ttf",
        "C:\\Windows\\Fonts\\segoeuib.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
    };

    std::string reg_path;
    for (const char *p : reg_candidates) {
        if (fs::exists(p)) { reg_path = p; break; }
    }
    std::string semi_path;
    for (const char *p : semi_candidates) {
        if (fs::exists(p)) { semi_path = p; break; }
    }
    if (semi_path.empty()) semi_path = reg_path;

    if (!reg_path.empty()) {
        out.body     = io.Fonts->AddFontFromFileTTF(reg_path.c_str(), 14.0f, &cfg);
        out.semibold = io.Fonts->AddFontFromFileTTF(semi_path.c_str(), 14.0f, &cfg);
        out.title    = io.Fonts->AddFontFromFileTTF(semi_path.c_str(), 17.5f, &cfg);
        out.small    = io.Fonts->AddFontFromFileTTF(reg_path.c_str(), 12.5f, &cfg);
        io.FontDefault = out.body;
    } else {
        out.body = out.semibold = out.title = out.small = io.Fonts->AddFontDefault();
    }

    // Native Windows Fluent / MDL2 icon font (zero crude hand-drawn glyphs on Windows)
    const char *icon_candidates[] = {
        "C:\\Windows\\Fonts\\SegoeIcons.ttf",
        "C:\\Windows\\Fonts\\segmdl2.ttf",
    };
    for (const char *p : icon_candidates) {
        if (fs::exists(p)) {
            ImFontConfig icfg;
            icfg.OversampleH = 3;
            icfg.OversampleV = 3;
            icfg.PixelSnapH = true;
            icfg.RasterizerDensity = std::clamp(dpi_scale, 1.0f, 3.0f);
            out.icons = io.Fonts->AddFontFromFileTTF(p, 16.0f, &icfg);
            break;
        }
    }
}

struct AccentSpec {
    const char *name;
    ImVec4 base;
    ImVec4 hover;
    ImVec4 active;
};

static constexpr AccentSpec kAccents[5] = {
    {"Amber",   {0.918f, 0.345f, 0.047f, 1.0f}, {0.976f, 0.451f, 0.086f, 1.0f}, {0.761f, 0.255f, 0.047f, 1.0f}},
    {"Cobalt",  {0.145f, 0.388f, 0.922f, 1.0f}, {0.231f, 0.510f, 0.965f, 1.0f}, {0.114f, 0.306f, 0.847f, 1.0f}},
    {"Emerald", {0.020f, 0.588f, 0.412f, 1.0f}, {0.063f, 0.725f, 0.506f, 1.0f}, {0.016f, 0.471f, 0.341f, 1.0f}},
    {"Crimson", {0.863f, 0.149f, 0.149f, 1.0f}, {0.937f, 0.267f, 0.267f, 1.0f}, {0.725f, 0.110f, 0.110f, 1.0f}},
    {"Violet",  {0.486f, 0.227f, 0.929f, 1.0f}, {0.545f, 0.361f, 0.965f, 1.0f}, {0.427f, 0.157f, 0.851f, 1.0f}},
};

struct ThemeColors {
    bool light = false;
    int accent_idx = 0;
    ImU32 canvas_bg, rail_bg, card_bg, dev_card_bg, ctrl_bg, ctrl_hov;
    ImU32 seg_track, seg_sel, seg_hov, rail_sel, rail_hov;
    ImU32 text_pri, text_sec, text_muted, icon_muted, card_rim, top_hi;
    ImU32 accent, accent_hov, accent_act, switch_off, switch_off_bd;
    ImVec4 clear_col, title_vec, muted_vec;
};

static ThemeColors g_theme;

static void sync_win_titlebar_theme(SDL_Window *win, bool light) {
#ifdef _WIN32
    if (!win) return;
    SDL_PropertiesID props = SDL_GetWindowProperties(win);
    HWND hwnd = static_cast<HWND>(SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    if (!hwnd) return;
    using DwmSetAttrFn = HRESULT(WINAPI *)(HWND, DWORD, LPCVOID, DWORD);
    static DwmSetAttrFn fn = nullptr;
    static bool tried = false;
    if (!tried) {
        tried = true;
        HMODULE h = LoadLibraryA("dwmapi.dll");
        if (h) fn = reinterpret_cast<DwmSetAttrFn>(GetProcAddress(h, "DwmSetWindowAttribute"));
    }
    if (fn) {
        BOOL dark = light ? FALSE : TRUE;
        fn(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
        fn(hwnd, 19 /* Win10 1903 fallback */, &dark, sizeof(dark));
    }
#else
    (void) win;
    (void) light;
#endif
}

static void apply_native_theme(bool light = false, int accent_idx = 0, SDL_Window *win = nullptr) {
    accent_idx = std::clamp(accent_idx, 0, 4);
    const auto &ac = kAccents[accent_idx];
    g_theme.light = light;
    g_theme.accent_idx = accent_idx;
    g_theme.accent     = ImGui::ColorConvertFloat4ToU32(ac.base);
    g_theme.accent_hov = ImGui::ColorConvertFloat4ToU32(ac.hover);
    g_theme.accent_act = ImGui::ColorConvertFloat4ToU32(ac.active);

    if (light) ImGui::StyleColorsLight();
    else       ImGui::StyleColorsDark();

    ImGuiStyle &st = ImGui::GetStyle();
    st.WindowRounding    = 8.0f;
    st.ChildRounding     = 6.0f;
    st.FrameRounding     = 6.0f;
    st.PopupRounding     = 8.0f;
    st.GrabRounding      = 6.0f;
    st.ScrollbarRounding = 6.0f;
    st.WindowBorderSize  = 1.0f;
    st.FrameBorderSize   = 0.0f;
    st.WindowPadding     = ImVec2(16.0f, 14.0f);
    st.FramePadding      = ImVec2(10.0f, 6.0f);
    st.ItemSpacing       = ImVec2(8.0f, 6.0f);
    st.ScrollbarSize     = 8.0f;

    ImVec4 *c = st.Colors;
    if (!light) {
        g_theme.canvas_bg     = IM_COL32(22, 23, 27, 255);
        g_theme.rail_bg       = IM_COL32(17, 18, 21, 255);
        g_theme.card_bg       = IM_COL32(27, 29, 35, 255);
        g_theme.dev_card_bg   = IM_COL32(23, 25, 31, 255);
        g_theme.ctrl_bg       = IM_COL32(30, 32, 39, 255);
        g_theme.ctrl_hov      = IM_COL32(42, 46, 58, 255);
        g_theme.seg_track     = IM_COL32(16, 17, 20, 255);
        g_theme.seg_sel       = IM_COL32(42, 45, 55, 255);
        g_theme.seg_hov       = IM_COL32(26, 28, 34, 255);
        g_theme.rail_sel      = IM_COL32(31, 34, 43, 255);
        g_theme.rail_hov      = IM_COL32(25, 27, 33, 255);
        g_theme.text_pri      = IM_COL32(244, 245, 247, 255);
        g_theme.text_sec      = IM_COL32(186, 190, 200, 255);
        g_theme.text_muted    = IM_COL32(125, 131, 145, 255);
        g_theme.icon_muted    = IM_COL32(168, 174, 186, 255);
        g_theme.card_rim      = IM_COL32(48, 52, 64, 140);
        g_theme.top_hi        = IM_COL32(255, 255, 255, 18);
        g_theme.switch_off    = IM_COL32(34, 37, 46, 255);
        g_theme.switch_off_bd = IM_COL32(52, 56, 68, 255);
        g_theme.clear_col     = ImVec4(0.086f, 0.090f, 0.106f, 1.0f);
        g_theme.title_vec     = ImVec4(0.95f, 0.96f, 0.97f, 1.0f);
        g_theme.muted_vec     = ImVec4(0.50f, 0.53f, 0.60f, 1.0f);

        c[ImGuiCol_WindowBg]         = ImVec4(0.086f, 0.090f, 0.106f, 1.00f);
        c[ImGuiCol_ChildBg]          = ImVec4(0.067f, 0.071f, 0.082f, 1.00f);
        c[ImGuiCol_PopupBg]          = ImVec4(0.098f, 0.102f, 0.122f, 0.99f);
        c[ImGuiCol_Border]           = ImVec4(0.157f, 0.165f, 0.196f, 1.00f);
        c[ImGuiCol_FrameBg]          = ImVec4(0.063f, 0.067f, 0.078f, 1.00f);
        c[ImGuiCol_FrameBgHovered]   = ImVec4(0.102f, 0.110f, 0.129f, 1.00f);
        c[ImGuiCol_FrameBgActive]    = ImVec4(0.125f, 0.133f, 0.157f, 1.00f);
        c[ImGuiCol_Button]           = ImVec4(0.114f, 0.122f, 0.145f, 1.00f);
        c[ImGuiCol_ButtonHovered]    = ImVec4(0.149f, 0.161f, 0.188f, 1.00f);
        c[ImGuiCol_ButtonActive]     = ImVec4(0.184f, 0.196f, 0.231f, 1.00f);
        c[ImGuiCol_Text]             = ImVec4(0.929f, 0.937f, 0.949f, 1.00f);
        c[ImGuiCol_TextDisabled]     = ImVec4(0.490f, 0.514f, 0.569f, 1.00f);
        c[ImGuiCol_TitleBg]          = ImVec4(0.067f, 0.071f, 0.082f, 1.00f);
        c[ImGuiCol_TitleBgActive]    = ImVec4(0.086f, 0.090f, 0.106f, 1.00f);
        c[ImGuiCol_Separator]        = ImVec4(0.133f, 0.141f, 0.165f, 1.00f);
    } else {
        g_theme.canvas_bg     = IM_COL32(234, 237, 243, 255); // #EAEDF3 stone canvas
        g_theme.rail_bg       = IM_COL32(218, 223, 233, 255); // #DADFE9 distinct slate rail
        g_theme.card_bg       = IM_COL32(255, 255, 255, 255); // #FFFFFF elevated card
        g_theme.dev_card_bg   = IM_COL32(204, 210, 223, 255); // #CCD2DF anchored device block
        g_theme.ctrl_bg       = IM_COL32(210, 216, 228, 255); // #D2D8E4 tactile button
        g_theme.ctrl_hov      = IM_COL32(194, 201, 216, 255); // #C2C9D8 hover
        g_theme.seg_track     = IM_COL32(223, 227, 236, 255); // #DFE3EC clear recessed track
        g_theme.seg_sel       = IM_COL32(255, 255, 255, 255); // #FFFFFF crisp selected pill
        g_theme.seg_hov       = IM_COL32(236, 239, 246, 255);
        g_theme.rail_sel      = IM_COL32(255, 255, 255, 255);
        g_theme.rail_hov      = IM_COL32(232, 236, 244, 255);
        g_theme.text_pri      = IM_COL32(17, 20, 28, 255);    // #11141C
        g_theme.text_sec      = IM_COL32(52, 59, 74, 255);    // #343B4A
        g_theme.text_muted    = IM_COL32(88, 97, 116, 255);   // #586174
        g_theme.icon_muted    = IM_COL32(68, 76, 94, 255);    // #444C5E
        g_theme.card_rim      = IM_COL32(194, 201, 215, 255); // #C2C9D7 crisp border
        g_theme.top_hi        = IM_COL32(255, 255, 255, 220);
        g_theme.switch_off    = IM_COL32(182, 190, 205, 255); // #B6BECD visible off-track
        g_theme.switch_off_bd = IM_COL32(156, 165, 182, 255);
        g_theme.clear_col     = ImVec4(0.918f, 0.929f, 0.953f, 1.0f);
        g_theme.title_vec     = ImVec4(0.067f, 0.078f, 0.110f, 1.0f);
        g_theme.muted_vec     = ImVec4(0.345f, 0.380f, 0.455f, 1.0f);

        c[ImGuiCol_WindowBg]         = ImVec4(0.918f, 0.929f, 0.953f, 1.00f);
        c[ImGuiCol_ChildBg]          = ImVec4(0.855f, 0.875f, 0.914f, 1.00f);
        c[ImGuiCol_PopupBg]          = ImVec4(1.000f, 1.000f, 1.000f, 0.99f);
        c[ImGuiCol_Border]           = ImVec4(0.761f, 0.788f, 0.843f, 1.00f);
        c[ImGuiCol_FrameBg]          = ImVec4(0.875f, 0.890f, 0.925f, 1.00f);
        c[ImGuiCol_FrameBgHovered]   = ImVec4(0.824f, 0.847f, 0.894f, 1.00f);
        c[ImGuiCol_FrameBgActive]    = ImVec4(0.776f, 0.804f, 0.863f, 1.00f);
        c[ImGuiCol_Button]           = ImVec4(0.824f, 0.847f, 0.894f, 1.00f);
        c[ImGuiCol_ButtonHovered]    = ImVec4(0.761f, 0.788f, 0.847f, 1.00f);
        c[ImGuiCol_ButtonActive]     = ImVec4(0.706f, 0.737f, 0.804f, 1.00f);
        c[ImGuiCol_Text]             = ImVec4(0.067f, 0.078f, 0.110f, 1.00f);
        c[ImGuiCol_TextDisabled]     = ImVec4(0.345f, 0.380f, 0.455f, 1.00f);
        c[ImGuiCol_TitleBg]          = ImVec4(0.855f, 0.875f, 0.914f, 1.00f);
        c[ImGuiCol_TitleBgActive]    = ImVec4(0.918f, 0.929f, 0.953f, 1.00f);
        c[ImGuiCol_Separator]        = ImVec4(0.761f, 0.788f, 0.843f, 1.00f);
    }

    c[ImGuiCol_Header]           = ImVec4(ac.base.x, ac.base.y, ac.base.z, 0.22f);
    c[ImGuiCol_HeaderHovered]    = ImVec4(ac.base.x, ac.base.y, ac.base.z, 0.34f);
    c[ImGuiCol_HeaderActive]     = ImVec4(ac.base.x, ac.base.y, ac.base.z, 0.48f);
    c[ImGuiCol_CheckMark]        = ac.hover;
    c[ImGuiCol_SliderGrab]       = ac.hover;
    c[ImGuiCol_SliderGrabActive] = ac.base;
    if (win) sync_win_titlebar_theme(win, light);
}

static bool draw_native_switch(const char *id, bool *v, std::unordered_map<ImGuiID, float> &anims) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = 36.0f;
    const float h = 20.0f;
    bool clicked = ImGui::InvisibleButton(id, ImVec2(w, h));
    if (clicked) *v = !(*v);

    ImGuiID gid = ImGui::GetItemID();
    float t = animate_id(anims, gid, *v ? 1.0f : 0.0f, 18.0f);
    ImDrawList *dl = ImGui::GetWindowDrawList();
    float r = h * 0.5f;

    ImU32 track = lerp_col(g_theme.switch_off, g_theme.accent, t);
    ImU32 border = lerp_col(g_theme.switch_off_bd, g_theme.accent_hov, t);
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), track, r);
    dl->AddRect(p, ImVec2(p.x + w, p.y + h), border, r, 0, 1.0f);

    float kx = lerp_f(p.x + r, p.x + w - r, t);
    float ky = p.y + r;
    dl->AddCircleFilled(ImVec2(kx, ky), r - 3.0f, IM_COL32(255, 255, 255, 255), 18);
    return clicked;
}

static bool draw_segmented(const char *id_prefix, const char *const *items, int count,
                           int *current, float total_w, float height) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float r = 6.0f;

    dl->AddRectFilled(p, ImVec2(p.x + total_w, p.y + height), g_theme.seg_track, r);

    float seg_w = (total_w - 4.0f) / static_cast<float>(count);
    bool changed = false;

    for (int i = 0; i < count; ++i) {
        ImVec2 s0(p.x + 2.0f + seg_w * i, p.y + 2.0f);
        ImVec2 s1(s0.x + seg_w, p.y + height - 2.0f);
        ImGui::SetCursorScreenPos(s0);
        char bid[48];
        std::snprintf(bid, sizeof(bid), "%s_%d", id_prefix, i);
        if (ImGui::InvisibleButton(bid, ImVec2(seg_w, height - 4.0f))) {
            if (*current != i) {
                *current = i;
                changed = true;
            }
        }
        bool sel = (*current == i);
        bool hov = ImGui::IsItemHovered();
        if (sel) {
            dl->AddRectFilled(s0, s1, g_theme.seg_sel, r - 1.5f);
            if (g_theme.light) {
                dl->AddRect(s0, s1, g_theme.card_rim, r - 1.5f, 0, 1.0f);
            }
        } else if (hov) {
            dl->AddRectFilled(s0, s1, g_theme.seg_hov, r - 1.5f);
        }

        ImVec2 tsz = ImGui::CalcTextSize(items[i]);
        ImU32 tcol = sel ? g_theme.text_pri
                         : (hov ? g_theme.text_sec : g_theme.text_muted);
        dl->AddText(ImVec2(s0.x + (seg_w - tsz.x) * 0.5f, s0.y + ((height - 4.0f) - tsz.y) * 0.5f),
                    tcol, items[i]);
    }
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + height));
    return changed;
}

static bool draw_action_button(const char *id, const char *label, ImVec2 size, bool primary,
                               ImFont *font, std::unordered_map<ImGuiID, float> &anims) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool clicked = ImGui::InvisibleButton(id, size);
    bool hov = ImGui::IsItemHovered();
    bool held = ImGui::IsItemActive();
    float ht = animate_id(anims, ImGui::GetItemID(), hov ? 1.0f : 0.0f);

    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 p1(p.x + size.x, p.y + size.y);
    const float r = 6.0f;

    if (primary) {
        if (!held) {
            dl->AddRectFilled(ImVec2(p.x + 1.0f, p.y + 2.0f), ImVec2(p1.x - 1.0f, p1.y + 3.0f),
                              IM_COL32(0, 0, 0, g_theme.light ? 28 : 56), r);
        }
        ImVec2 fp0(p.x, p.y + (held ? 1.0f : 0.0f));
        ImVec2 fp1(p1.x, p1.y + (held ? 1.0f : 0.0f));
        ImU32 bg = held ? g_theme.accent_act : lerp_col(g_theme.accent, g_theme.accent_hov, ht);
        dl->AddRectFilled(fp0, fp1, bg, r);
        dl->AddLine(ImVec2(fp0.x + r, fp0.y + 0.8f), ImVec2(fp1.x - r, fp0.y + 0.8f),
                    IM_COL32(255, 255, 255, 70), 1.0f);
    } else {
        ImU32 bg = held ? g_theme.seg_track : lerp_col(g_theme.ctrl_bg, g_theme.ctrl_hov, ht);
        dl->AddRectFilled(p, p1, bg, r);
    }

    if (font) ImGui::PushFont(font);
    ImVec2 tsz = ImGui::CalcTextSize(label);
    ImU32 tcol = primary ? IM_COL32(255, 255, 255, 255) : g_theme.text_pri;
    dl->AddText(ImVec2(p.x + (size.x - tsz.x) * 0.5f, p.y + (size.y - tsz.y) * 0.5f), tcol, label);
    if (font) ImGui::PopFont();
    return clicked;
}

// Consistent 1.5px geometric vector icons
enum class VecIcon {
    Monitor, Gamepad, Refresh, Collapse, Expand, Home, Back, Switcher,
    VolUp, VolDown, Camera, Power, Fullscreen, Keymap, Eye, Edit, Settings, Globe, Sun, Moon, Palette
};

static void draw_vec_icon(ImDrawList *dl, VecIcon icon, ImVec2 c, float s, ImU32 col) {
    float hs = s * 0.5f;
    const float th = 1.5f;
    switch (icon) {
        case VecIcon::Monitor:
            dl->AddRect(ImVec2(c.x - hs, c.y - hs * 0.78f), ImVec2(c.x + hs, c.y + hs * 0.42f), col, 2.0f, 0, th);
            dl->AddLine(ImVec2(c.x, c.y + hs * 0.42f), ImVec2(c.x, c.y + hs * 0.78f), col, th);
            dl->AddLine(ImVec2(c.x - hs * 0.45f, c.y + hs * 0.78f), ImVec2(c.x + hs * 0.45f, c.y + hs * 0.78f), col, th);
            break;
        case VecIcon::Gamepad:
            dl->AddCircle(c, hs * 0.72f, col, 20, th);
            dl->AddLine(ImVec2(c.x - hs, c.y), ImVec2(c.x - hs * 0.35f, c.y), col, th);
            dl->AddLine(ImVec2(c.x + hs * 0.35f, c.y), ImVec2(c.x + hs, c.y), col, th);
            dl->AddLine(ImVec2(c.x, c.y - hs), ImVec2(c.x, c.y - hs * 0.35f), col, th);
            dl->AddLine(ImVec2(c.x, c.y + hs * 0.35f), ImVec2(c.x, c.y + hs), col, th);
            break;
        case VecIcon::Refresh:
            dl->PathArcTo(c, hs * 0.72f, 0.4f, 5.5f, 16);
            dl->PathStroke(col, 0, th);
            dl->AddLine(ImVec2(c.x + hs * 0.35f, c.y - hs * 0.75f), ImVec2(c.x + hs * 0.78f, c.y - hs * 0.50f), col, th);
            dl->AddLine(ImVec2(c.x + hs * 0.78f, c.y - hs * 0.50f), ImVec2(c.x + hs * 0.55f, c.y - hs * 0.08f), col, th);
            break;
        case VecIcon::Collapse:
            dl->AddLine(ImVec2(c.x - 4.0f, c.y - 4.0f), ImVec2(c.x, c.y), col, th);
            dl->AddLine(ImVec2(c.x, c.y), ImVec2(c.x - 4.0f, c.y + 4.0f), col, th);
            dl->AddLine(ImVec2(c.x + 0.5f, c.y - 4.0f), ImVec2(c.x + 4.5f, c.y), col, th);
            dl->AddLine(ImVec2(c.x + 4.5f, c.y), ImVec2(c.x + 0.5f, c.y + 4.0f), col, th);
            break;
        case VecIcon::Expand:
            dl->AddLine(ImVec2(c.x + 4.0f, c.y - 4.0f), ImVec2(c.x, c.y), col, th);
            dl->AddLine(ImVec2(c.x, c.y), ImVec2(c.x + 4.0f, c.y + 4.0f), col, th);
            dl->AddLine(ImVec2(c.x - 0.5f, c.y - 4.0f), ImVec2(c.x - 4.5f, c.y), col, th);
            dl->AddLine(ImVec2(c.x - 4.5f, c.y), ImVec2(c.x - 0.5f, c.y + 4.0f), col, th);
            break;
        case VecIcon::Home:
            dl->AddTriangle(ImVec2(c.x, c.y - hs * 0.92f),
                            ImVec2(c.x - hs * 0.95f, c.y - hs * 0.02f),
                            ImVec2(c.x + hs * 0.95f, c.y - hs * 0.02f), col, th);
            dl->AddRect(ImVec2(c.x - hs * 0.62f, c.y - hs * 0.02f),
                        ImVec2(c.x + hs * 0.62f, c.y + hs * 0.82f), col, 1.0f, 0, th);
            dl->AddRectFilled(ImVec2(c.x - hs * 0.20f, c.y + hs * 0.28f),
                              ImVec2(c.x + hs * 0.20f, c.y + hs * 0.82f), col, 0.5f);
            break;
        case VecIcon::Back:
            dl->AddLine(ImVec2(c.x + hs * 0.72f, c.y), ImVec2(c.x - hs * 0.68f, c.y), col, th + 0.2f);
            dl->AddLine(ImVec2(c.x - hs * 0.68f, c.y), ImVec2(c.x - hs * 0.05f, c.y - hs * 0.60f), col, th + 0.2f);
            dl->AddLine(ImVec2(c.x - hs * 0.68f, c.y), ImVec2(c.x - hs * 0.05f, c.y + hs * 0.60f), col, th + 0.2f);
            break;
        case VecIcon::Switcher:
            dl->AddRect(ImVec2(c.x - hs * 0.8f, c.y - hs * 0.6f), ImVec2(c.x + hs * 0.25f, c.y + hs * 0.45f), col, 1.5f, 0, th);
            dl->AddRect(ImVec2(c.x - hs * 0.2f, c.y - hs * 0.2f), ImVec2(c.x + hs * 0.8f, c.y + hs * 0.75f), col, 1.5f, 0, th);
            break;
        case VecIcon::VolUp: {
            // Speaker cone on left + '+' on right
            ImVec2 spk[4] = {
                ImVec2(c.x - hs * 0.88f, c.y - hs * 0.30f),
                ImVec2(c.x - hs * 0.48f, c.y - hs * 0.30f),
                ImVec2(c.x - hs * 0.10f, c.y - hs * 0.72f),
                ImVec2(c.x - hs * 0.10f, c.y + hs * 0.72f),
            };
            dl->AddQuadFilled(spk[0], spk[1], ImVec2(c.x - hs * 0.48f, c.y + hs * 0.30f),
                              ImVec2(c.x - hs * 0.88f, c.y + hs * 0.30f), col);
            dl->AddQuadFilled(spk[1], spk[2], spk[3], ImVec2(c.x - hs * 0.48f, c.y + hs * 0.30f), col);
            dl->AddLine(ImVec2(c.x + hs * 0.22f, c.y), ImVec2(c.x + hs * 0.90f, c.y), col, th);
            dl->AddLine(ImVec2(c.x + hs * 0.56f, c.y - hs * 0.34f), ImVec2(c.x + hs * 0.56f, c.y + hs * 0.34f), col, th);
            break;
        }
        case VecIcon::VolDown: {
            // Speaker cone on left + '-' on right
            ImVec2 spk[4] = {
                ImVec2(c.x - hs * 0.88f, c.y - hs * 0.30f),
                ImVec2(c.x - hs * 0.48f, c.y - hs * 0.30f),
                ImVec2(c.x - hs * 0.10f, c.y - hs * 0.72f),
                ImVec2(c.x - hs * 0.10f, c.y + hs * 0.72f),
            };
            dl->AddQuadFilled(spk[0], spk[1], ImVec2(c.x - hs * 0.48f, c.y + hs * 0.30f),
                              ImVec2(c.x - hs * 0.88f, c.y + hs * 0.30f), col);
            dl->AddQuadFilled(spk[1], spk[2], spk[3], ImVec2(c.x - hs * 0.48f, c.y + hs * 0.30f), col);
            dl->AddLine(ImVec2(c.x + hs * 0.22f, c.y), ImVec2(c.x + hs * 0.90f, c.y), col, th);
            break;
        }
        case VecIcon::Camera:
            // Camera body + top viewfinder bump + lens ring + shutter dot
            dl->AddRect(ImVec2(c.x - hs * 0.88f, c.y - hs * 0.42f), ImVec2(c.x + hs * 0.88f, c.y + hs * 0.68f), col, 2.2f, 0, th);
            dl->AddRectFilled(ImVec2(c.x - hs * 0.36f, c.y - hs * 0.74f), ImVec2(c.x + hs * 0.36f, c.y - hs * 0.42f), col, 1.2f);
            dl->AddCircle(ImVec2(c.x, c.y + hs * 0.12f), hs * 0.34f, col, 20, th);
            dl->AddCircleFilled(ImVec2(c.x + hs * 0.56f, c.y - hs * 0.16f), 1.2f, col);
            break;
        case VecIcon::Power:
            dl->PathArcTo(c, hs * 0.68f, -1.0f, 4.14f, 20);
            dl->PathStroke(col, 0, th + 0.1f);
            dl->AddLine(ImVec2(c.x, c.y - hs * 0.90f), ImVec2(c.x, c.y - hs * 0.08f), col, th + 0.2f);
            break;
        case VecIcon::Fullscreen:
            dl->AddLine(ImVec2(c.x - hs * 0.88f, c.y - hs * 0.88f), ImVec2(c.x - hs * 0.28f, c.y - hs * 0.88f), col, th);
            dl->AddLine(ImVec2(c.x - hs * 0.88f, c.y - hs * 0.88f), ImVec2(c.x - hs * 0.88f, c.y - hs * 0.28f), col, th);
            dl->AddLine(ImVec2(c.x + hs * 0.88f, c.y - hs * 0.88f), ImVec2(c.x + hs * 0.28f, c.y - hs * 0.88f), col, th);
            dl->AddLine(ImVec2(c.x + hs * 0.88f, c.y - hs * 0.88f), ImVec2(c.x + hs * 0.88f, c.y - hs * 0.28f), col, th);
            dl->AddLine(ImVec2(c.x - hs * 0.88f, c.y + hs * 0.88f), ImVec2(c.x - hs * 0.28f, c.y + hs * 0.88f), col, th);
            dl->AddLine(ImVec2(c.x - hs * 0.88f, c.y + hs * 0.88f), ImVec2(c.x - hs * 0.88f, c.y + hs * 0.28f), col, th);
            dl->AddLine(ImVec2(c.x + hs * 0.88f, c.y + hs * 0.88f), ImVec2(c.x + hs * 0.28f, c.y + hs * 0.88f), col, th);
            dl->AddLine(ImVec2(c.x + hs * 0.88f, c.y + hs * 0.88f), ImVec2(c.x + hs * 0.88f, c.y + hs * 0.28f), col, th);
            break;
        case VecIcon::Keymap: {
            // 4-key WASD cluster icon
            float kw = hs * 0.56f;
            float g = 1.2f;
            // Top key (W)
            dl->AddRect(ImVec2(c.x - kw * 0.5f, c.y - kw - g * 0.5f),
                        ImVec2(c.x + kw * 0.5f, c.y - g * 0.5f), col, 1.5f, 0, th);
            // Bottom 3 keys (A, S, D)
            dl->AddRect(ImVec2(c.x - kw * 1.5f - g, c.y + g * 0.5f),
                        ImVec2(c.x - kw * 0.5f - g, c.y + kw + g * 0.5f), col, 1.5f, 0, th);
            dl->AddRect(ImVec2(c.x - kw * 0.5f, c.y + g * 0.5f),
                        ImVec2(c.x + kw * 0.5f, c.y + kw + g * 0.5f), col, 1.5f, 0, th);
            dl->AddRect(ImVec2(c.x + kw * 0.5f + g, c.y + g * 0.5f),
                        ImVec2(c.x + kw * 1.5f + g, c.y + kw + g * 0.5f), col, 1.5f, 0, th);
            break;
        }
        case VecIcon::Eye:
            dl->AddEllipse(c, ImVec2(hs * 0.88f, hs * 0.50f), col, 0.0f, 20, th);
            dl->AddCircleFilled(c, hs * 0.24f, col, 14);
            break;
        case VecIcon::Edit:
            dl->AddLine(ImVec2(c.x - hs * 0.65f, c.y + hs * 0.65f),
                        ImVec2(c.x + hs * 0.45f, c.y - hs * 0.45f), col, th + 0.3f);
            dl->AddLine(ImVec2(c.x + hs * 0.25f, c.y - hs * 0.65f),
                        ImVec2(c.x + hs * 0.65f, c.y - hs * 0.25f), col, th + 0.3f);
            dl->AddLine(ImVec2(c.x - hs * 0.72f, c.y + hs * 0.72f),
                        ImVec2(c.x - hs * 0.35f, c.y + hs * 0.72f), col, th);
            break;
        case VecIcon::Settings:
            // Clean circular Session Info 'i' badge
            dl->AddCircle(c, hs * 0.82f, col, 24, th);
            dl->AddCircleFilled(ImVec2(c.x, c.y - hs * 0.36f), 1.35f, col);
            dl->AddLine(ImVec2(c.x, c.y - hs * 0.08f), ImVec2(c.x, c.y + hs * 0.44f), col, th + 0.3f);
            break;
        case VecIcon::Globe:
            dl->AddCircle(c, hs * 0.82f, col, 24, th);
            dl->AddLine(ImVec2(c.x - hs * 0.82f, c.y), ImVec2(c.x + hs * 0.82f, c.y), col, th * 0.85f);
            dl->AddEllipse(c, ImVec2(hs * 0.40f, hs * 0.82f), col, 0.0f, 20, th * 0.85f);
            break;
        case VecIcon::Sun:
            dl->AddCircle(c, hs * 0.42f, col, 16, th);
            for (int i = 0; i < 8; ++i) {
                float a = static_cast<float>(i) * 0.785398f;
                dl->AddLine(ImVec2(c.x + std::cos(a) * hs * 0.64f, c.y + std::sin(a) * hs * 0.64f),
                            ImVec2(c.x + std::cos(a) * hs * 0.90f, c.y + std::sin(a) * hs * 0.90f), col, th);
            }
            break;
        case VecIcon::Moon:
            dl->PathArcTo(c, hs * 0.72f, 0.5f, 4.6f, 20);
            dl->PathStroke(col, 0, th + 0.2f);
            break;
        case VecIcon::Palette:
            dl->AddCircle(c, hs * 0.80f, col, 20, th);
            dl->AddCircleFilled(ImVec2(c.x - hs * 0.30f, c.y - hs * 0.24f), 1.4f, col);
            dl->AddCircleFilled(ImVec2(c.x + hs * 0.16f, c.y - hs * 0.34f), 1.4f, col);
            dl->AddCircleFilled(ImVec2(c.x + hs * 0.36f, c.y + hs * 0.06f), 1.4f, col);
            break;
    }
}

static uint32_t fluent_codepoint(VecIcon icon) {
    switch (icon) {
        case VecIcon::Monitor:    return 0xE7F4; // TVMonitor
        case VecIcon::Gamepad:    return 0xE7FC; // Game
        case VecIcon::Refresh:    return 0xE72C; // Refresh
        case VecIcon::Collapse:   return 0xE76C; // ChevronRight
        case VecIcon::Expand:     return 0xE76B; // ChevronLeft
        case VecIcon::Home:       return 0xE80F; // Home
        case VecIcon::Back:       return 0xE72B; // Back
        case VecIcon::Switcher:   return 0xE7C4; // SwitchApps
        case VecIcon::VolUp:      return 0xE995; // Volume3
        case VecIcon::VolDown:    return 0xE993; // Volume1
        case VecIcon::Camera:     return 0xE722; // Camera
        case VecIcon::Power:      return 0xE7E8; // PowerButton
        case VecIcon::Fullscreen: return 0xE740; // FullScreen
        case VecIcon::Keymap:     return 0xE765; // KeyboardClassic
        case VecIcon::Eye:        return 0xE7B3; // RedEye / View
        case VecIcon::Edit:       return 0xE70F; // Edit
        case VecIcon::Settings:   return 0xE946; // Info
        case VecIcon::Globe:      return 0xE774; // Globe
        case VecIcon::Sun:        return 0xE706; // Brightness (Sun)
        case VecIcon::Moon:       return 0xE708; // QuietHours (Moon)
        case VecIcon::Palette:    return 0xE790; // Color (Palette)
    }
    return 0;
}

static void draw_icon(ImDrawList *dl, ImFont *icon_font, VecIcon icon, ImVec2 c, float size, ImU32 col) {
    uint32_t cp = fluent_codepoint(icon);
    if (icon_font && cp >= 0xE000) {
        char utf8[5] = {
            static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)),
            static_cast<char>(0x80 | ((cp >> 6) & 0x3F)),
            static_cast<char>(0x80 | (cp & 0x3F)),
            '\0', '\0'
        };
        ImVec2 tsz = icon_font->CalcTextSizeA(size, FLT_MAX, 0.0f, utf8);
        dl->AddText(icon_font, size, ImVec2(std::floor(c.x - tsz.x * 0.5f + 0.5f),
                                            std::floor(c.y - tsz.y * 0.5f + 0.5f)), col, utf8);
        return;
    }
    draw_vec_icon(dl, icon, c, size, col);
}

static void show_toast(const std::string &msg) {
    g_ui.toast_msg = msg;
    g_ui.toast_until_ms = SDL_GetTicks() + 2500;
}

static void send_keycode(enum android_keycode keycode, enum android_metastate meta = AMETA_NONE) {
    if (!g_ui.controller) return;
    struct sc_control_msg msg;
    std::memset(&msg, 0, sizeof(msg));
    msg.type = SC_CONTROL_MSG_TYPE_INJECT_KEYCODE;
    msg.inject_keycode.action = AKEY_EVENT_ACTION_DOWN;
    msg.inject_keycode.keycode = keycode;
    msg.inject_keycode.repeat = 0;
    msg.inject_keycode.metastate = meta;
    sc_controller_push_msg(g_ui.controller, &msg);

    msg.inject_keycode.action = AKEY_EVENT_ACTION_UP;
    sc_controller_push_msg(g_ui.controller, &msg);
}

static void send_display_power(bool on) {
    if (!g_ui.controller) return;
    struct sc_control_msg msg;
    std::memset(&msg, 0, sizeof(msg));
    msg.type = SC_CONTROL_MSG_TYPE_SET_DISPLAY_POWER;
    msg.set_display_power.on = on;
    sc_controller_push_msg(g_ui.controller, &msg);
    g_ui.screen_power_on = on;
}

static void take_screenshot(const SDL_FRect &video_rect) {
    if (!g_ui.renderer || video_rect.w < 4 || video_rect.h < 4) return;
    SDL_Rect r = {
        static_cast<int>(video_rect.x),
        static_cast<int>(video_rect.y),
        static_cast<int>(video_rect.w),
        static_cast<int>(video_rect.h),
    };
    SDL_Surface *surf = SDL_RenderReadPixels(g_ui.renderer, &r);
    if (!surf) {
        show_toast("Screenshot failed");
        return;
    }

    fs::path dir = dex_km::get_exe_dir_path() / "screenshots";
    std::error_code ec;
    fs::create_directories(dir, ec);

    std::time_t t = std::time(nullptr);
    std::tm tm_now{};
#ifdef _WIN32
    localtime_s(&tm_now, &t);
#else
    localtime_r(&t, &tm_now);
#endif
    char fname[64];
    std::snprintf(fname, sizeof(fname), "JessicaDeX-%04d%02d%02d-%02d%02d%02d.png",
                  tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday,
                  tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec);
    fs::path out = dir / fname;
    if (SDL_SavePNG(surf, dex_km::path_to_utf8(out).c_str())) {
        show_toast(std::string("Saved ") + fname);
    } else {
        show_toast("Could not save screenshot");
    }
    SDL_DestroySurface(surf);
}

static void open_screenshots_dir() {
    fs::path dir = dex_km::get_exe_dir_path() / "screenshots";
    std::error_code ec;
    fs::create_directories(dir, ec);
#ifdef _WIN32
    ShellExecuteW(nullptr, L"open", dir.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#else
    std::string dir_str = dir.string();
    pid_t pid = fork();
    if (pid == 0) {
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        char *const argv[] = {
            const_cast<char *>("xdg-open"),
            const_cast<char *>(dir_str.c_str()),
            nullptr,
        };
        execvp("xdg-open", argv);
        _exit(127);
    } else if (pid > 0) {
        // Avoid leaving zombie processes without blocking UI
        pid_t waiter = fork();
        if (waiter == 0) {
            int st = 0;
            waitpid(pid, &st, 0);
            _exit(0);
        } else if (waiter > 0) {
            int st = 0;
            waitpid(waiter, &st, WNOHANG);
        }
    }
#endif
}

static void refresh_profiles() {
    g_ui.profile_files = dex_km::list_profile_files();
    g_ui.selected_profile_idx = -1;
    if (g_ui.profile_files.empty()) return;

    for (size_t i = 0; i < g_ui.profile_files.size(); ++i) {
        std::string stem = dex_km::path_to_utf8(dex_km::path_from_utf8(g_ui.profile_files[i]).stem());
        if (!g_ui.cfg.active_profile.empty() && stem == g_ui.cfg.active_profile) {
            g_ui.selected_profile_idx = static_cast<int>(i);
            break;
        }
    }
    if (g_ui.selected_profile_idx < 0) {
        g_ui.selected_profile_idx = 0;
    }
    dex_km::KeyMapProfile p;
    if (dex_km::load_profile(g_ui.profile_files[g_ui.selected_profile_idx], p)) {
        dex_km::KeymapperEngine::instance().set_profile(p);
    }
}

struct AdbDeviceEntry {
    std::string serial;
    std::string model;
    std::string android_ver;
    std::string manufacturer;
    int sdk_int = 0;
    bool is_wifi = false;
    bool has_root = false;
};

struct DevicePropCache {
    std::string android_ver;
    std::string manufacturer;
    int sdk_int = 0;
    bool has_root = false;
};

static bool is_valid_serial(const std::string &s) {
    if (s.empty() || s.size() > 128 || s[0] == '-') {
        return false;
    }
    for (unsigned char c : s) {
        bool ok = (c >= '0' && c <= '9') ||
                  (c >= 'a' && c <= 'z') ||
                  (c >= 'A' && c <= 'Z') ||
                  c == '.' || c == '_' || c == '-' || c == ':';
        if (!ok) {
            return false;
        }
    }
    return true;
}

static bool is_valid_wifi_addr(const std::string &addr) {
    if (addr.empty() || addr.size() > 64 || addr[0] == '-') {
        return false;
    }
    size_t colon_count = 0;
    size_t colon_pos = std::string::npos;
    for (size_t i = 0; i < addr.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(addr[i]);
        bool ok = (c >= '0' && c <= '9') ||
                  (c >= 'a' && c <= 'z') ||
                  (c >= 'A' && c <= 'Z') ||
                  c == '.' || c == '_' || c == '-' || c == ':';
        if (!ok) {
            return false;
        }
        if (c == ':') {
            ++colon_count;
            colon_pos = i;
        }
    }
    if (colon_count > 1) {
        return false;
    }
    if (colon_count == 1) {
        if (colon_pos == 0 || colon_pos + 1 >= addr.size()) {
            return false;
        }
        unsigned long port = 0;
        for (size_t i = colon_pos + 1; i < addr.size(); ++i) {
            char c = addr[i];
            if (c < '0' || c > '9') {
                return false;
            }
            port = port * 10 + static_cast<unsigned long>(c - '0');
            if (port > 65535) {
                return false;
            }
        }
        if (port == 0) {
            return false;
        }
    }
    return true;
}

#ifdef _WIN32
static std::wstring utf8_to_wide(const std::string &utf8) {
    if (utf8.empty()) return {};
    int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(),
                                   static_cast<int>(utf8.size()), nullptr, 0);
    if (wlen <= 0) return {};
    std::wstring out(static_cast<size_t>(wlen), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(),
                        static_cast<int>(utf8.size()), out.data(), wlen);
    return out;
}

static std::wstring quote_win_arg(const std::wstring &arg) {
    if (arg.empty()) {
        return L"\"\"";
    }
    if (arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
        return arg;
    }
    std::wstring out;
    out.push_back(L'"');
    size_t backslashes = 0;
    for (wchar_t ch : arg) {
        if (ch == L'\\') {
            ++backslashes;
        } else if (ch == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
            backslashes = 0;
        } else {
            out.append(backslashes, L'\\');
            out.push_back(ch);
            backslashes = 0;
        }
    }
    out.append(backslashes * 2, L'\\');
    out.push_back(L'"');
    return out;
}
#endif

static std::string run_adb_argv(const std::vector<std::string> &args,
                                uint32_t timeout_ms = 3000,
                                const std::atomic<bool> *cancel = nullptr) {
    static constexpr size_t kMaxOutputBytes = 65536;
    std::string output;
    const auto start = std::chrono::steady_clock::now();

#ifdef _WIN32
    fs::path adb_path = dex_km::get_exe_dir_path() / L"adb.exe";
    std::error_code ec;
    std::wstring adb_exe = fs::exists(adb_path, ec) ? adb_path.wstring() : L"adb.exe";
    std::wstring cmdline = quote_win_arg(adb_exe);
    for (const auto &a : args) {
        cmdline.push_back(L' ');
        cmdline += quote_win_arg(utf8_to_wide(a));
    }

    SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE hRead = nullptr, hWrite = nullptr;
    if (CreatePipe(&hRead, &hWrite, &sa, 0)) {
        SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        si.hStdOutput = hWrite;
        si.hStdError = hWrite;
        PROCESS_INFORMATION pi{};
        std::vector<wchar_t> mutable_cmd(cmdline.begin(), cmdline.end());
        mutable_cmd.push_back(L'\0');
        if (CreateProcessW(nullptr, mutable_cmd.data(), nullptr, nullptr, TRUE,
                           CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            CloseHandle(hWrite);
            hWrite = nullptr;
            char buf[512];
            for (;;) {
                DWORD avail = 0;
                while (PeekNamedPipe(hRead, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
                    DWORD to_read = std::min<DWORD>(avail, sizeof(buf));
                    DWORD n = 0;
                    if (!ReadFile(hRead, buf, to_read, &n, nullptr) || n == 0) {
                        break;
                    }
                    if (output.size() < kMaxOutputBytes) {
                        size_t take = std::min<size_t>(n, kMaxOutputBytes - output.size());
                        output.append(buf, take);
                    }
                }
                DWORD wait_rc = WaitForSingleObject(pi.hProcess, 25);
                if (wait_rc == WAIT_OBJECT_0) {
                    // Drain remaining bytes after process exit
                    while (PeekNamedPipe(hRead, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
                        DWORD to_read = std::min<DWORD>(avail, sizeof(buf));
                        DWORD n = 0;
                        if (!ReadFile(hRead, buf, to_read, &n, nullptr) || n == 0) {
                            break;
                        }
                        if (output.size() < kMaxOutputBytes) {
                            size_t take = std::min<size_t>(n, kMaxOutputBytes - output.size());
                            output.append(buf, take);
                        }
                    }
                    break;
                }
                auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - start).count();
                if (elapsed >= static_cast<long long>(timeout_ms) || (cancel && cancel->load())) {
                    TerminateProcess(pi.hProcess, 1);
                    WaitForSingleObject(pi.hProcess, 200);
                    break;
                }
            }
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
        }
        if (hWrite) CloseHandle(hWrite);
        CloseHandle(hRead);
    }
#else
    int pipefd[2] = {-1, -1};
    if (pipe(pipefd) != 0) {
        return output;
    }
    pid_t pid = fork();
    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        return output;
    }
    if (pid == 0) {
        close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        dup2(pipefd[1], STDERR_FILENO);
        close(pipefd[1]);
        int devnull = open("/dev/null", O_RDONLY);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            close(devnull);
        }
        std::vector<char *> c_argv;
        c_argv.reserve(args.size() + 2);
        c_argv.push_back(const_cast<char *>("adb"));
        for (const auto &a : args) {
            c_argv.push_back(const_cast<char *>(a.c_str()));
        }
        c_argv.push_back(nullptr);
        execvp("adb", c_argv.data());
        _exit(127);
    }

    close(pipefd[1]);
    int flags = fcntl(pipefd[0], F_GETFL, 0);
    if (flags >= 0) {
        fcntl(pipefd[0], F_SETFL, flags | O_NONBLOCK);
    }

    char buf[512];
    bool timed_out = false;
    bool eof = false;
    while (!eof) {
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count();
        if (elapsed >= static_cast<long long>(timeout_ms) || (cancel && cancel->load())) {
            timed_out = true;
            break;
        }
        int remaining = static_cast<int>(std::min<long long>(50, static_cast<long long>(timeout_ms) - elapsed));
        if (remaining < 1) remaining = 1;

        struct pollfd pfd{};
        pfd.fd = pipefd[0];
        pfd.events = POLLIN | POLLHUP;
        int rc = poll(&pfd, 1, remaining);
        if (rc > 0) {
            for (;;) {
                ssize_t n = read(pipefd[0], buf, sizeof(buf));
                if (n > 0) {
                    if (output.size() < kMaxOutputBytes) {
                        size_t take = std::min<size_t>(static_cast<size_t>(n), kMaxOutputBytes - output.size());
                        output.append(buf, take);
                    }
                } else if (n == 0) {
                    eof = true;
                    break;
                } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    break;
                } else if (errno == EINTR) {
                    continue;
                } else {
                    eof = true;
                    break;
                }
            }
        } else if (rc < 0 && errno != EINTR) {
            break;
        }
    }

    if (timed_out) {
        kill(pid, SIGKILL);
    }
    close(pipefd[0]);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
#endif
    return output;
}

static void trim_crlf(std::string &s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '\t')) {
        s.pop_back();
    }
}

static void trim_ws(std::string &s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n')) {
        ++start;
    }
    if (start > 0) {
        s.erase(0, start);
    }
    trim_crlf(s);
}

static std::vector<AdbDeviceEntry> probe_adb_devices(
    std::unordered_map<std::string, DevicePropCache> &prop_cache,
    bool recheck_root,
    const std::atomic<bool> *cancel) {
    std::vector<AdbDeviceEntry> list;
    std::string output = run_adb_argv({"devices", "-l"}, 2500, cancel);
    if (cancel && cancel->load()) {
        return list;
    }

    std::unordered_map<std::string, bool> seen;
    std::istringstream iss(output);
    std::string line;
    while (std::getline(iss, line)) {
        if (cancel && cancel->load()) {
            break;
        }
        if (line.empty() || line.rfind("List of", 0) == 0 || line.rfind("*", 0) == 0) {
            continue;
        }
        std::istringstream ls(line);
        std::string serial, state;
        if (!(ls >> serial >> state) || state != "device" || !is_valid_serial(serial)) {
            continue;
        }
        seen[serial] = true;

        std::string model = serial;
        std::string tok;
        while (ls >> tok) {
            if (tok.rfind("model:", 0) == 0) {
                model = tok.substr(6);
                std::replace(model.begin(), model.end(), '_', '-');
                break;
            }
        }

        AdbDeviceEntry entry;
        entry.serial = serial;
        entry.model = model;
        entry.is_wifi = (serial.find(':') != std::string::npos);

        auto cit = prop_cache.find(serial);
        if (cit != prop_cache.end() && !recheck_root) {
            entry.android_ver = cit->second.android_ver;
            entry.manufacturer = cit->second.manufacturer;
            entry.sdk_int = cit->second.sdk_int;
            entry.has_root = cit->second.has_root;
        } else {
            std::string props = run_adb_argv(
                {"-s", serial, "shell",
                 "getprop ro.build.version.release; getprop ro.build.version.sdk; getprop ro.product.manufacturer; su -c id 2>/dev/null"},
                2500, cancel);
            std::istringstream piss(props);
            std::string rel, sdk_str, mfg;
            if (std::getline(piss, rel)) {
                trim_crlf(rel);
                entry.android_ver = rel;
            }
            if (std::getline(piss, sdk_str)) {
                trim_crlf(sdk_str);
                entry.sdk_int = std::atoi(sdk_str.c_str());
            }
            if (std::getline(piss, mfg)) {
                trim_crlf(mfg);
                entry.manufacturer = mfg;
            }
            entry.has_root = (props.find("uid=0(") != std::string::npos);
            prop_cache[serial] = DevicePropCache{
                entry.android_ver, entry.manufacturer, entry.sdk_int, entry.has_root
            };
        }

        list.push_back(entry);
    }

    // Drop disconnected serials so replugging re-probes properties and root
    for (auto it = prop_cache.begin(); it != prop_cache.end();) {
        if (seen.find(it->first) == seen.end()) {
            it = prop_cache.erase(it);
        } else {
            ++it;
        }
    }
    return list;
}

} // namespace

extern "C" {

bool sc_ui_run_launcher(struct scrcpy_options *opts) {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        return false;
    }

    const int win_w = 640;
    const int win_h = 444;
    SDL_Window *win = SDL_CreateWindow("JessicaDeX", win_w, win_h, SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!win) {
        SDL_Quit();
        return false;
    }
    SDL_Renderer *ren = SDL_CreateRenderer(win, nullptr);
    if (!ren) {
        SDL_DestroyWindow(win);
        SDL_Quit();
        return false;
    }

    dex_km::UiConfig saved_cfg = dex_km::load_ui_config();
    bool light_theme = saved_cfg.light_theme;
    int accent_idx = std::clamp(saved_cfg.accent_palette, 0, 4);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    FontSet fonts;
    load_native_fonts(fonts, SDL_GetWindowPixelDensity(win));
    apply_native_theme(light_theme, accent_idx, win);
    ImGui_ImplSDL3_InitForSDLRenderer(win, ren);
    ImGui_ImplSDLRenderer3_Init(ren);

    std::unordered_map<ImGuiID, float> anims;
    std::mutex dev_mtx;
    std::condition_variable dev_cv;
    std::atomic<bool> stop_probe{false};
    std::atomic<bool> force_probe{false};
    std::atomic<bool> force_recheck_root{false};
    std::vector<AdbDeviceEntry> shared_devices;
    std::vector<AdbDeviceEntry> devices;
    int selected_dev = -1;
    std::string selected_serial;

    std::thread probe_thread([&]() {
        std::unordered_map<std::string, DevicePropCache> prop_cache;
        while (!stop_probe.load()) {
            force_probe.store(false);
            bool recheck_root = force_recheck_root.exchange(false);
            auto found = probe_adb_devices(prop_cache, recheck_root, &stop_probe);
            if (stop_probe.load()) {
                break;
            }
            {
                std::lock_guard<std::mutex> lk(dev_mtx);
                shared_devices = std::move(found);
            }
            std::unique_lock<std::mutex> lk(dev_mtx);
            dev_cv.wait_for(lk, std::chrono::milliseconds(1200), [&]() {
                return stop_probe.load() || force_probe.load();
            });
        }
    });

    int preset_mode = std::clamp(saved_cfg.launcher_mode, 0, 1);
    int res_idx = std::clamp(saved_cfg.launcher_res_idx, 0, 7);
    int dex_fps_idx = std::clamp(saved_cfg.launcher_fps_idx, 0, 2);
    int dex_br_idx = std::clamp(saved_cfg.launcher_br_idx, 0, 3);
    int gaming_res_idx = std::clamp(saved_cfg.launcher_gaming_res_idx, 0, 5);
    int gaming_fps_idx = std::clamp(saved_cfg.launcher_gaming_fps_idx, 0, 2);
    int gaming_br_idx = std::clamp(saved_cfg.launcher_gaming_br_idx, 0, 3);
    int lang = std::clamp(saved_cfg.language, 0, 1);
    bool enable_audio = saved_cfg.launcher_audio;
    int dex_screen_mode = std::clamp(saved_cfg.launcher_dex_screen_mode, 0, 2);
    int gaming_screen_mode = std::clamp(saved_cfg.launcher_gaming_screen_mode, 0, 2);
    char custom_disp_buf[64] = {};
    std::snprintf(custom_disp_buf, sizeof(custom_disp_buf), "%s",
                  saved_cfg.launcher_custom_display.empty() ? "1920x1080/160"
                                                            : saved_cfg.launcher_custom_display.c_str());
    char gaming_custom_buf[16] = {};
    std::snprintf(gaming_custom_buf, sizeof(gaming_custom_buf), "%s",
                  saved_cfg.launcher_gaming_custom_size.empty() ? "1600"
                                                                : saved_cfg.launcher_gaming_custom_size.c_str());
    char wifi_buf[64] = {};
    std::snprintf(wifi_buf, sizeof(wifi_buf), "%s", saved_cfg.last_wifi_addr.c_str());
    std::mutex wifi_mtx;
    std::string wifi_status;
    std::string wifi_connected_addr;
    std::atomic<bool> wifi_connecting{false};
    std::thread wifi_thread;

    const char *dex_res_values[] = {
        "1920x1080/160",
        "1920x1080/240",
        "2560x1440/200",
        "2560x1080/160",
        "1600x900/160",
        "1280x720/160",
        "3840x2160/320",
        nullptr,
    };
    const uint16_t gaming_max_sizes[] = {0, 1920, 1600, 1280, 960, 0};
    const char *fps_labels[] = {"60", "90", "120"};
    const char *br_labels[] = {"8M", "16M", "32M", "50M"};
    const uint32_t br_values[] = {8000000, 16000000, 32000000, 50000000};

    bool running = true;
    bool launched = false;
    bool open_nonroot_modal = false;
    bool open_nodev_modal = false;
    int active_frames = 20;
    bool any_popup_open = false;

    auto try_launch = [&]() {
        if (devices.empty() || selected_dev < 0 || selected_dev >= static_cast<int>(devices.size())) {
            open_nodev_modal = true;
            return;
        }
        if (preset_mode == 0 && !devices[selected_dev].has_root) {
            open_nonroot_modal = true;
            return;
        }
        launched = true;
        running = false;
    };

    while (running) {
        {
            std::lock_guard<std::mutex> lk(dev_mtx);
            devices = shared_devices;
        }
        if (devices.empty()) {
            selected_dev = -1;
            selected_serial.clear();
        } else {
            int match = -1;
            if (!selected_serial.empty()) {
                for (int i = 0; i < static_cast<int>(devices.size()); ++i) {
                    if (devices[i].serial == selected_serial) {
                        match = i;
                        break;
                    }
                }
            }
            selected_dev = (match >= 0) ? match : 0;
            selected_serial = devices[selected_dev].serial;
        }

        SDL_Event ev;
        int wait_ms = (active_frames > 0 || wifi_connecting.load()) ? 16 : 100;
        if (SDL_WaitEventTimeout(&ev, wait_ms)) {
            do {
                active_frames = 20;
                ImGui_ImplSDL3_ProcessEvent(&ev);
                if (ev.type == SDL_EVENT_QUIT || ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
                    running = false;
                }
                if (ev.type == SDL_EVENT_KEY_DOWN && ev.key.key == SDLK_RETURN &&
                    !ImGui::GetIO().WantTextInput && !any_popup_open) {
                    try_launch();
                }
                if (ev.type == SDL_EVENT_KEY_DOWN && ev.key.key == SDLK_ESCAPE && !any_popup_open) {
                    launched = false;
                    running = false;
                }
            } while (SDL_PollEvent(&ev));
        }
        if (active_frames > 0) {
            --active_frames;
        }

        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();

        ImGuiIO &io = ImGui::GetIO();
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(io.DisplaySize);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGuiWindowFlags wflags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                  ImGuiWindowFlags_NoSavedSettings;

        if (ImGui::Begin("##LauncherRoot", nullptr, wflags)) {
            ImDrawList *dl = ImGui::GetWindowDrawList();
            const float rail_w = 196.0f;
            const float H = io.DisplaySize.y;
            const float W = io.DisplaySize.x;

            // Left navigation rail surface — separated by surface tone, no harsh line
            dl->AddRectFilled(ImVec2(0, 0), ImVec2(rail_w, H), g_theme.rail_bg);

            // --- Left Rail: App title ---
            ImGui::SetCursorScreenPos(ImVec2(18.0f, 22.0f));
            ImGui::PushFont(fonts.title);
            ImGui::TextColored(g_theme.title_vec, "JessicaDeX");
            ImGui::PopFont();

            // --- Left Rail: Mode selector items ---
            auto draw_rail_item = [&](int mode_val, const char *id, VecIcon icon,
                                      const char *name, float y) {
                ImVec2 p0(12.0f, y);
                ImVec2 sz(rail_w - 24.0f, 38.0f);
                ImGui::SetCursorScreenPos(p0);
                if (ImGui::InvisibleButton(id, sz)) {
                    preset_mode = mode_val;
                    active_frames = 20;
                }
                bool sel = (preset_mode == mode_val);
                bool hov = ImGui::IsItemHovered();
                float ht = animate_id(anims, ImGui::GetItemID(), hov ? 1.0f : 0.0f);

                if (sel) {
                    dl->AddRectFilled(p0, ImVec2(p0.x + sz.x, p0.y + sz.y), g_theme.rail_sel, 8.0f);
                    if (g_theme.light) {
                        dl->AddRect(p0, ImVec2(p0.x + sz.x, p0.y + sz.y), g_theme.card_rim, 8.0f, 0, 1.0f);
                    }
                    dl->AddCircleFilled(ImVec2(p0.x + sz.x - 12.0f, p0.y + sz.y * 0.5f), 3.0f, g_theme.accent_hov, 12);
                } else if (ht > 0.02f) {
                    dl->AddRectFilled(p0, ImVec2(p0.x + sz.x, p0.y + sz.y),
                                      lerp_col(g_theme.rail_bg, g_theme.rail_hov, ht), 8.0f);
                }

                ImU32 icol = sel ? g_theme.accent_hov : g_theme.icon_muted;
                draw_icon(dl, fonts.icons, icon, ImVec2(p0.x + 18.0f, p0.y + sz.y * 0.5f), 15.0f, icol);

                ImGui::PushFont(sel ? fonts.semibold : fonts.body);
                ImU32 tcol = sel ? g_theme.text_pri : g_theme.text_sec;
                ImVec2 tsz = ImGui::CalcTextSize(name);
                dl->AddText(ImVec2(p0.x + 36.0f, p0.y + (sz.y - tsz.y) * 0.5f), tcol, name);
                ImGui::PopFont();
            };

            draw_rail_item(0, "##RailDeX", VecIcon::Monitor, "Samsung DeX", 64.0f);
            draw_rail_item(1, "##RailGame", VecIcon::Gamepad, "Gaming", 108.0f);

            // --- Left Rail: Wireless ADB (TCP/IP) ---
            float multi_dev_extra = (devices.size() > 1) ? 30.0f : 0.0f;
            float wifi_y = H - 150.0f - multi_dev_extra;
            ImGui::SetCursorScreenPos(ImVec2(14.0f, wifi_y));
            ImGui::PushFont(fonts.small);
            ImGui::TextColored(g_theme.muted_vec, "Wireless ADB");
            ImGui::PopFont();

            ImGui::SetCursorScreenPos(ImVec2(14.0f, wifi_y + 18.0f));
            ImGui::SetNextItemWidth(rail_w - 76.0f);
            ImGui::InputTextWithHint("##WifiAddr", "IP:5555", wifi_buf, sizeof(wifi_buf));
            ImGui::SetCursorScreenPos(ImVec2(rail_w - 58.0f, wifi_y + 18.0f));
            if (draw_action_button("##WifiBtn",
                                   wifi_connecting.load() ? "..." : tr(lang, "Link", "Konek"),
                                   ImVec2(44.0f, 26.0f), false, fonts.small, anims)
                && !wifi_connecting.load()) {
                std::string addr = wifi_buf;
                trim_ws(addr);
                if (!addr.empty()) {
                    if (addr.find(':') == std::string::npos) addr += ":5555";
                    if (!is_valid_wifi_addr(addr)) {
                        std::lock_guard<std::mutex> wlk(wifi_mtx);
                        wifi_status = "invalid";
                    } else {
                        if (wifi_thread.joinable()) {
                            wifi_thread.join();
                        }
                        wifi_connecting.store(true);
                        {
                            std::lock_guard<std::mutex> wlk(wifi_mtx);
                            wifi_status = "connecting";
                        }
                        wifi_thread = std::thread([&, addr]() {
                            std::string out = run_adb_argv({"connect", addr}, 4000, &stop_probe);
                            bool ok = (out.find("connected to") != std::string::npos);
                            {
                                std::lock_guard<std::mutex> wlk(wifi_mtx);
                                wifi_status = ok ? "ok" : "err";
                                if (ok) {
                                    wifi_connected_addr = addr;
                                }
                            }
                            wifi_connecting.store(false);
                            if (ok) {
                                force_recheck_root.store(true);
                                force_probe.store(true);
                                dev_cv.notify_all();
                            }
                        });
                    }
                }
            }
            std::string cur_wifi_status;
            std::string connected_addr_to_save;
            {
                std::lock_guard<std::mutex> wlk(wifi_mtx);
                cur_wifi_status = wifi_status;
                if (!wifi_connected_addr.empty()) {
                    connected_addr_to_save = std::move(wifi_connected_addr);
                    wifi_connected_addr.clear();
                }
            }
            if (!connected_addr_to_save.empty()) {
                saved_cfg.last_wifi_addr = connected_addr_to_save;
                dex_km::save_ui_config(saved_cfg);
            }
            if (!cur_wifi_status.empty()) {
                ImGui::SetCursorScreenPos(ImVec2(14.0f, wifi_y + 47.0f));
                ImGui::PushFont(fonts.small);
                if (cur_wifi_status == "ok") {
                    ImGui::TextColored(ImVec4(0.20f, 0.78f, 0.42f, 1.0f),
                                       "%s", tr(lang, "Connected", "Terhubung"));
                } else if (cur_wifi_status == "connecting") {
                    ImGui::TextColored(g_theme.muted_vec,
                                       "%s", tr(lang, "Connecting...", "Menyambungkan..."));
                } else if (cur_wifi_status == "invalid") {
                    ImGui::TextColored(ImVec4(0.92f, 0.45f, 0.30f, 1.0f),
                                       "%s", tr(lang, "Invalid address", "Alamat tidak valid"));
                } else {
                    ImGui::TextColored(ImVec4(0.92f, 0.45f, 0.30f, 1.0f),
                                       "%s", tr(lang, "Failed", "Gagal"));
                }
                ImGui::PopFont();
            }

            // --- Left Rail Bottom: Real-time Device Status card ---
            float dev_y = H - 68.0f - multi_dev_extra;
            dl->AddRectFilled(ImVec2(12.0f, dev_y - 10.0f), ImVec2(rail_w - 12.0f, H - 12.0f),
                              g_theme.dev_card_bg, 8.0f);

            bool connected = (selected_dev >= 0 && selected_dev < static_cast<int>(devices.size()));
            dl->AddCircleFilled(ImVec2(24.0f, dev_y + 7.0f), 3.5f,
                                connected ? IM_COL32(34, 197, 94, 255) : IM_COL32(217, 119, 6, 255), 12);

            ImGui::PushFont(fonts.semibold);
            std::string dev_title = connected ? devices[selected_dev].model : tr(lang, "No device", "Belum terhubung");
            dl->AddText(ImVec2(34.0f, dev_y), g_theme.text_pri, dev_title.c_str());
            ImGui::PopFont();

            if (connected) {
                const char *conn_tag = devices[selected_dev].is_wifi ? "Wi-Fi" : "USB";
                ImGui::PushFont(fonts.small);
                ImVec2 tsz = ImGui::CalcTextSize(conn_tag);
                float bx = rail_w - 20.0f - tsz.x - 8.0f;
                dl->AddRectFilled(ImVec2(bx, dev_y), ImVec2(rail_w - 20.0f, dev_y + tsz.y + 4.0f),
                                  g_theme.ctrl_bg, 4.0f);
                dl->AddText(ImVec2(bx + 4.0f, dev_y + 2.0f), g_theme.text_sec, conn_tag);
                ImGui::PopFont();
            }

            ImGui::PushFont(fonts.small);
            std::string dev_sub;
            if (connected) {
                const auto &d = devices[selected_dev];
                dev_sub = d.android_ver.empty() ? "Android" : ("Android " + d.android_ver);
                dev_sub += d.has_root ? "  |  Root" : tr(lang, "  |  No root", "  |  Non-root");
            } else {
                dev_sub = tr(lang, "Waiting for USB / Wi-Fi...", "Menunggu USB / Wi-Fi...");
            }
            dl->AddText(ImVec2(34.0f, dev_y + 18.0f), g_theme.text_muted, dev_sub.c_str());
            ImGui::PopFont();

            // If multiple devices exist, allow selecting active device
            if (devices.size() > 1) {
                ImGui::SetCursorScreenPos(ImVec2(14.0f, dev_y + 38.0f));
                ImGui::SetNextItemWidth(rail_w - 28.0f);
                std::string cur_d = devices[selected_dev].model;
                if (ImGui::BeginCombo("##MultiDev", cur_d.c_str())) {
                    for (int i = 0; i < static_cast<int>(devices.size()); ++i) {
                        std::string it = devices[i].model + (devices[i].is_wifi ? " (Wi-Fi)" : " (USB)");
                        if (ImGui::Selectable(it.c_str(), i == selected_dev)) {
                            selected_dev = i;
                            selected_serial = devices[i].serial;
                        }
                    }
                    ImGui::EndCombo();
                }
            }

            // --- Right Configuration Pane (Whitespace-grouped, zero divider clutter) ---
            const float px = rail_w + 28.0f;
            const float pw = W - rail_w - 56.0f;
            const float ctl_w = 216.0f;
            const float ctl_x = px + pw - ctl_w;

            // Mode header + Top-right utility icons (Palette, Light/Dark, Language)
            ImGui::SetCursorScreenPos(ImVec2(px, 22.0f));
            ImGui::PushFont(fonts.title);
            ImGui::TextColored(g_theme.title_vec, preset_mode == 0 ? "Samsung DeX" : "Gaming");
            ImGui::PopFont();

            const float icon_sz = 28.0f;
            const float icon_gap = 6.0f;
            auto top_icon_btn = [&](const char *id, VecIcon ic, ImVec2 pos, bool tinted = false) -> bool {
                ImGui::SetCursorScreenPos(pos);
                bool clicked = ImGui::InvisibleButton(id, ImVec2(icon_sz, icon_sz));
                bool hov = ImGui::IsItemHovered();
                float ht = animate_id(anims, ImGui::GetItemID(), hov ? 1.0f : 0.0f);
                dl->AddRectFilled(pos, ImVec2(pos.x + icon_sz, pos.y + icon_sz),
                                  lerp_col(g_theme.ctrl_bg, g_theme.ctrl_hov, ht), 7.0f);
                ImU32 icol = tinted ? g_theme.accent_hov : lerp_col(g_theme.icon_muted, g_theme.accent_hov, ht);
                draw_icon(dl, fonts.icons, ic,
                          ImVec2(pos.x + icon_sz * 0.5f, pos.y + icon_sz * 0.5f), 15.0f, icol);
                return clicked;
            };

            ImVec2 pal_pos(W - 28.0f - icon_sz * 3.0f - icon_gap * 2.0f, 18.0f);
            ImVec2 thm_pos(W - 28.0f - icon_sz * 2.0f - icon_gap, 18.0f);
            ImVec2 lng_pos(W - 28.0f - icon_sz, 18.0f);

            if (top_icon_btn("##PaletteBtn", VecIcon::Palette, pal_pos, true)) {
                ImGui::OpenPopup("##PalettePopup");
            }
            if (top_icon_btn("##ThemeBtn", light_theme ? VecIcon::Moon : VecIcon::Sun, thm_pos)) {
                light_theme = !light_theme;
                saved_cfg.light_theme = light_theme;
                apply_native_theme(light_theme, accent_idx, win);
                dex_km::save_ui_config(saved_cfg);
            }
            if (top_icon_btn("##LangIconBtn", VecIcon::Globe, lng_pos)) {
                lang = 1 - lang;
                saved_cfg.language = lang;
                dex_km::save_ui_config(saved_cfg);
            }

            // Compact inline palette picker popup (5 curated accent swatches)
            ImGui::SetNextWindowPos(ImVec2(pal_pos.x - 42.0f, pal_pos.y + icon_sz + 6.0f), ImGuiCond_Appearing);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));
            if (ImGui::BeginPopup("##PalettePopup")) {
                ImDrawList *pdl = ImGui::GetWindowDrawList();
                for (int i = 0; i < 5; ++i) {
                    if (i > 0) ImGui::SameLine(0.0f, 8.0f);
                    ImVec2 sp = ImGui::GetCursorScreenPos();
                    char sid[24];
                    std::snprintf(sid, sizeof(sid), "##Sw%d", i);
                    if (ImGui::InvisibleButton(sid, ImVec2(22.0f, 22.0f))) {
                        accent_idx = i;
                        saved_cfg.accent_palette = accent_idx;
                        apply_native_theme(light_theme, accent_idx);
                        dex_km::save_ui_config(saved_cfg);
                        ImGui::CloseCurrentPopup();
                    }
                    ImVec2 sc(sp.x + 11.0f, sp.y + 11.0f);
                    ImU32 scol = ImGui::ColorConvertFloat4ToU32(kAccents[i].hover);
                    pdl->AddCircleFilled(sc, 8.5f, scol, 20);
                    if (i == accent_idx) {
                        pdl->AddCircle(sc, 10.5f, g_theme.text_pri, 20, 1.5f);
                    }
                }
                ImGui::EndPopup();
            }
            ImGui::PopStyleVar();

            // Subtle tonal card container behind settings rows
            bool show_custom_row = (preset_mode == 0 && res_idx == 7) || (preset_mode == 1 && gaming_res_idx == 5);
            int visible_rows = show_custom_row ? 6 : 5;
            float row_y = 66.0f;
            const float row_h = 42.0f;
            float card_h = visible_rows * row_h + 22.0f;
            ImVec2 c0(px - 14.0f, row_y - 8.0f);
            ImVec2 c1(px + pw + 14.0f, row_y - 8.0f + card_h);
            if (g_theme.light) {
                dl->AddRectFilled(ImVec2(c0.x + 1.0f, c0.y + 3.0f), ImVec2(c1.x - 1.0f, c1.y + 4.0f),
                                  IM_COL32(20, 28, 48, 16), 10.0f);
            }
            dl->AddRectFilled(c0, c1, g_theme.card_bg, 10.0f);
            if (g_theme.light) {
                dl->AddRect(c0, c1, g_theme.card_rim, 10.0f, 0, 1.0f);
            } else {
                dl->AddLine(ImVec2(c0.x + 10.0f, c0.y + 0.8f), ImVec2(c1.x - 10.0f, c0.y + 0.8f),
                            g_theme.top_hi, 1.0f);
            }

            auto row_label = [&](const char *lbl, float y) {
                ImVec2 sz = ImGui::CalcTextSize(lbl);
                dl->AddText(ImVec2(px, y + (row_h - sz.y) * 0.5f), g_theme.text_sec, lbl);
            };

            const char *dex_res_labels[] = {
                "1920 x 1080  (FHD, 160 DPI)",
                "1920 x 1080  (FHD Large, 240 DPI)",
                "2560 x 1440  (QHD 2K, 200 DPI)",
                "2560 x 1080  (Ultrawide, 160 DPI)",
                "1600 x 900   (HD+, 160 DPI)",
                "1280 x 720   (HD, 160 DPI)",
                "3840 x 2160  (4K UHD, 320 DPI)",
                tr(lang, "Custom...", "Kustom..."),
            };
            const char *gaming_res_labels[] = {
                tr(lang, "Native (Full resolution)", "Native (Resolusi penuh)"),
                tr(lang, "1920 px (FHD)", "1920 px (FHD)"),
                tr(lang, "1600 px (HD+)", "1600 px (HD+)"),
                tr(lang, "1280 px (HD, Low latency)", "1280 px (HD, Latensi rendah)"),
                tr(lang, "960 px  (Ultra fast)", "960 px  (Sangat cepat)"),
                tr(lang, "Custom...", "Kustom..."),
            };

            // Row 1: Display
            row_label(tr(lang, "Display", "Layar"), row_y);
            ImGui::SetCursorScreenPos(ImVec2(ctl_x, row_y + 7.0f));
            ImGui::SetNextItemWidth(ctl_w);
            if (preset_mode == 0) {
                ImGui::Combo("##ResCombo", &res_idx, dex_res_labels, IM_ARRAYSIZE(dex_res_labels));
            } else {
                ImGui::Combo("##GamingResCombo", &gaming_res_idx, gaming_res_labels, IM_ARRAYSIZE(gaming_res_labels));
            }
            row_y += row_h;

            if (preset_mode == 0 && res_idx == 7) {
                row_label(tr(lang, "Custom", "Kustom"), row_y);
                ImGui::SetCursorScreenPos(ImVec2(ctl_x, row_y + 7.0f));
                ImGui::SetNextItemWidth(ctl_w);
                ImGui::InputTextWithHint("##CustomDisp", "1920x1080/160", custom_disp_buf, sizeof(custom_disp_buf));
                row_y += row_h;
            } else if (preset_mode == 1 && gaming_res_idx == 5) {
                row_label(tr(lang, "Max size", "Ukuran maks"), row_y);
                ImGui::SetCursorScreenPos(ImVec2(ctl_x, row_y + 7.0f));
                ImGui::SetNextItemWidth(ctl_w);
                ImGui::InputTextWithHint("##GamingCustomSize", "e.g. 1440 (px)", gaming_custom_buf, sizeof(gaming_custom_buf),
                                         ImGuiInputTextFlags_CharsDecimal);
                row_y += row_h;
            }

            // Row 2: FPS
            int &cur_fps_idx = (preset_mode == 0) ? dex_fps_idx : gaming_fps_idx;
            int &cur_br_idx = (preset_mode == 0) ? dex_br_idx : gaming_br_idx;
            row_label("FPS", row_y);
            ImGui::SetCursorScreenPos(ImVec2(ctl_x, row_y + 7.0f));
            draw_segmented("##FpsSeg", fps_labels, 3, &cur_fps_idx, ctl_w, 28.0f);
            row_y += row_h;

            // Row 3: Bitrate
            row_label("Bitrate", row_y);
            ImGui::SetCursorScreenPos(ImVec2(ctl_x, row_y + 7.0f));
            draw_segmented("##BrSeg", br_labels, 4, &cur_br_idx, ctl_w, 28.0f);
            row_y += row_h + 6.0f;

            // Row 4: Audio
            row_label("Audio", row_y);
            ImGui::SetCursorScreenPos(ImVec2(px + pw - 36.0f, row_y + 11.0f));
            draw_native_switch("##AudioSw", &enable_audio, anims);
            row_y += row_h;

            // Row 5: Phone screen (On / Dim / Off)
            int &cur_screen_mode = (preset_mode == 0) ? dex_screen_mode : gaming_screen_mode;
            const char *screen_mode_labels[] = {
                tr(lang, "On", "Nyala"),
                tr(lang, "Dim", "Redup"),
                tr(lang, "Off", "Mati"),
            };
            row_label(tr(lang, "Phone screen", "Layar HP"), row_y);
            ImGui::SetCursorScreenPos(ImVec2(ctl_x, row_y + 7.0f));
            draw_segmented("##ScreenSeg", screen_mode_labels, 3, &cur_screen_mode, ctl_w, 28.0f);
            row_y += row_h;

            // Contextual non-blocking hint (DeX prerequisite or Gaming Screen-off throttle warning)
            if (preset_mode == 1 && gaming_screen_mode == 2) {
                ImGui::SetCursorScreenPos(ImVec2(px - 10.0f, H - 56.0f));
                ImGui::PushFont(fonts.small);
                ImGui::PushTextWrapPos(W - 220.0f);
                ImGui::TextColored(ImVec4(0.92f, 0.65f, 0.22f, 1.0f), "%s",
                                   tr(lang,
                                      "Note: Screen Off may throttle FPS; use Dim for full speed.",
                                      "Info: Layar Mati bisa turunkan FPS; pakai Redup agar tetap lancar."));
                ImGui::PopTextWrapPos();
                ImGui::PopFont();
            } else if (preset_mode == 0 && connected) {
                const auto &d = devices[selected_dev];
                std::string mfg_lower = d.manufacturer;
                for (char &ch : mfg_lower) {
                    if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
                }
                bool is_samsung = (mfg_lower.find("samsung") != std::string::npos);
                if (!mfg_lower.empty() && (!is_samsung || (d.sdk_int > 0 && d.sdk_int != 37))) {
                    ImGui::SetCursorScreenPos(ImVec2(px - 10.0f, H - 56.0f));
                    ImGui::PushFont(fonts.small);
                    ImGui::PushTextWrapPos(W - 220.0f);
                    ImGui::TextColored(ImVec4(0.92f, 0.65f, 0.22f, 1.0f), "%s",
                                       tr(lang,
                                          "Note: DeX tested on Samsung One UI 9.0 (API 37).",
                                          "Info: DeX teruji di Samsung One UI 9.0 (API 37)."));
                    ImGui::PopTextWrapPos();
                    ImGui::PopFont();
                }
            }

            // Footer action bar (clean right-aligned Cancel + Primary Start, no divider line)
            const float btn_h = 32.0f;
            const float start_w = 104.0f;
            const float cancel_w = 78.0f;
            float btn_y = H - 22.0f - btn_h;

            ImGui::SetCursorScreenPos(ImVec2(W - 28.0f - start_w - 10.0f - cancel_w, btn_y));
            if (draw_action_button("##CancelBtn", tr(lang, "Cancel", "Batal"), ImVec2(cancel_w, btn_h), false, fonts.body, anims)) {
                launched = false;
                running = false;
            }
            ImGui::SetCursorScreenPos(ImVec2(W - 28.0f - start_w, btn_y));
            if (draw_action_button("##StartBtn", tr(lang, "Start", "Mulai"), ImVec2(start_w, btn_h), true, fonts.semibold, anims)) {
                try_launch();
            }

            // In-launcher modal popups (no external Windows MessageBox)
            if (open_nonroot_modal) {
                ImGui::OpenPopup("##NonRootDeXModal");
                open_nonroot_modal = false;
            }
            if (open_nodev_modal) {
                ImGui::OpenPopup("##NoDevModal");
                open_nodev_modal = false;
            }

            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18.0f, 16.0f));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.0f);
            ImGui::SetNextWindowPos(ImVec2(W * 0.5f, H * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
            ImGui::SetNextWindowSize(ImVec2(360.0f, 0.0f), ImGuiCond_Always);
            if (ImGui::BeginPopupModal("##NonRootDeXModal", nullptr,
                                       ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
                ImGui::PushFont(fonts.title);
                ImGui::TextColored(g_theme.title_vec, "%s",
                                   tr(lang, "Root required", "Butuh akses root"));
                ImGui::PopFont();
                ImGui::Spacing();
                ImGui::PushTextWrapPos(324.0f);
                ImGui::Text("%s",
                            tr(lang,
                               "Samsung DeX mode requires root access on the device. Use Gaming mode if the device is not rooted.",
                               "Mode Samsung DeX memerlukan akses root pada perangkat. Gunakan mode Gaming jika perangkat tidak di-root."));
                ImGui::PopTextWrapPos();
                ImGui::Spacing();
                ImGui::Spacing();

                float bw_sw = 116.0f;
                float bw_rc = 86.0f;
                float bw_ok = 66.0f;
                ImGui::SetCursorPosX(360.0f - 18.0f - bw_sw - 8.0f - bw_rc - 8.0f - bw_ok);
                if (draw_action_button("##NrCloseBtn", tr(lang, "Close", "Tutup"), ImVec2(bw_ok, 30.0f), false, fonts.body, anims)) {
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine(0.0f, 8.0f);
                if (draw_action_button("##NrRecheckBtn", tr(lang, "Recheck", "Cek Lagi"), ImVec2(bw_rc, 30.0f), false, fonts.body, anims)) {
                    force_recheck_root.store(true);
                    force_probe.store(true);
                    dev_cv.notify_all();
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine(0.0f, 8.0f);
                if (draw_action_button("##NrGamingBtn", tr(lang, "Gaming mode", "Mode Gaming"), ImVec2(bw_sw, 30.0f), true, fonts.semibold, anims)) {
                    preset_mode = 1;
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }

            ImGui::SetNextWindowPos(ImVec2(W * 0.5f, H * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
            ImGui::SetNextWindowSize(ImVec2(380.0f, 0.0f), ImGuiCond_Always);
            if (ImGui::BeginPopupModal("##NoDevModal", nullptr,
                                       ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
                ImGui::PushFont(fonts.title);
                ImGui::TextColored(g_theme.title_vec, "%s",
                                   tr(lang, "No Device Connected", "Perangkat Belum Terhubung"));
                ImGui::PopFont();
                ImGui::Spacing();
                ImGui::PushTextWrapPos(344.0f);
                ImGui::Text("%s",
                            tr(lang,
                               "Connect your phone via USB (with USB Debugging enabled) or link via Wireless ADB.",
                               "Hubungkan HP lewat USB (USB Debugging aktif) atau sambungkan lewat Wireless ADB."));
                ImGui::PopTextWrapPos();
                ImGui::Spacing();
                ImGui::Spacing();
                ImGui::SetCursorPosX(380.0f - 18.0f - 80.0f);
                if (draw_action_button("##NdOkBtn", "OK", ImVec2(80.0f, 30.0f), true, fonts.semibold, anims)) {
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            ImGui::PopStyleVar(2);
            any_popup_open = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId);
        }
        ImGui::End();
        ImGui::PopStyleVar(3);

        ImGui::Render();
        SDL_SetRenderDrawColor(ren,
            static_cast<Uint8>(g_theme.clear_col.x * 255.0f),
            static_cast<Uint8>(g_theme.clear_col.y * 255.0f),
            static_cast<Uint8>(g_theme.clear_col.z * 255.0f), 255);
        SDL_RenderClear(ren);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), ren);
        SDL_RenderPresent(ren);
    }

    stop_probe.store(true);
    dev_cv.notify_all();
    if (wifi_thread.joinable()) {
        wifi_thread.join();
    }
    if (probe_thread.joinable()) {
        probe_thread.join();
    }

    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();

    if (!launched) {
        return false;
    }

    // Persist launcher preferences
    saved_cfg.launcher_mode = preset_mode;
    saved_cfg.launcher_res_idx = res_idx;
    saved_cfg.launcher_fps_idx = dex_fps_idx;
    saved_cfg.launcher_br_idx = dex_br_idx;
    saved_cfg.launcher_gaming_res_idx = gaming_res_idx;
    saved_cfg.launcher_gaming_fps_idx = gaming_fps_idx;
    saved_cfg.launcher_gaming_br_idx = gaming_br_idx;
    saved_cfg.launcher_gaming_custom_size = gaming_custom_buf;
    saved_cfg.launcher_audio = enable_audio;
    saved_cfg.launcher_dex_screen_mode = dex_screen_mode;
    saved_cfg.launcher_gaming_screen_mode = gaming_screen_mode;
    saved_cfg.launcher_screen_off = (dex_screen_mode == 2);
    saved_cfg.launcher_custom_display = custom_disp_buf;
    saved_cfg.last_wifi_addr = wifi_buf;
    saved_cfg.language = lang;
    saved_cfg.light_theme = light_theme;
    saved_cfg.accent_palette = accent_idx;
    dex_km::save_ui_config(saved_cfg);

    // Populate scrcpy_options
    if (selected_dev >= 0 && selected_dev < static_cast<int>(devices.size())) {
        g_opt_serial = devices[selected_dev].serial;
        opts->serial = g_opt_serial.c_str();
    }
    opts->root_mode = (preset_mode == 0);
    opts->dex_mode = (preset_mode == 0);
    opts->vd_desktop_mode = (preset_mode == 0);
    g_launch_gaming_mode = (preset_mode == 1);

    if (preset_mode == 0) {
        if (res_idx == 7) {
            std::string custom = custom_disp_buf;
            g_opt_new_display = custom.empty() ? "1920x1080/160" : custom;
        } else {
            g_opt_new_display = dex_res_values[std::clamp(res_idx, 0, 6)];
        }
        opts->new_display = g_opt_new_display.c_str();
        opts->max_size = 0;
    } else {
        opts->new_display = nullptr;
        if (gaming_res_idx == 5) {
            int val = std::atoi(gaming_custom_buf);
            opts->max_size = (val > 0) ? static_cast<uint16_t>(std::clamp(val, 320, 4096)) : 0;
        } else {
            opts->max_size = gaming_max_sizes[std::clamp(gaming_res_idx, 0, 4)];
        }
    }
    int active_fps_idx = (preset_mode == 0) ? dex_fps_idx : gaming_fps_idx;
    int active_br_idx = (preset_mode == 0) ? dex_br_idx : gaming_br_idx;
    g_opt_max_fps = fps_labels[active_fps_idx];
    opts->max_fps = g_opt_max_fps.c_str();
    opts->video_bit_rate = br_values[active_br_idx];
    opts->audio = enable_audio;
    opts->audio_playback = enable_audio;
    opts->audio_buffer = SC_TICK_FROM_MS(30);
    int active_screen_mode = (preset_mode == 0) ? dex_screen_mode : gaming_screen_mode;
    opts->turn_screen_off = (active_screen_mode == 2);
    opts->dim_screen = (active_screen_mode == 1);
    opts->keyboard_input_mode = (preset_mode == 0)
        ? SC_KEYBOARD_INPUT_MODE_UHID
        : SC_KEYBOARD_INPUT_MODE_SDK;
    opts->mouse_input_mode = SC_MOUSE_INPUT_MODE_SDK;

    static const struct sc_mouse_binding_set forward = {
        SC_MOUSE_BINDING_CLICK, SC_MOUSE_BINDING_CLICK,
        SC_MOUSE_BINDING_CLICK, SC_MOUSE_BINDING_CLICK,
    };
    static const struct sc_mouse_binding_set sec = {
        SC_MOUSE_BINDING_BACK, SC_MOUSE_BINDING_HOME,
        SC_MOUSE_BINDING_APP_SWITCH, SC_MOUSE_BINDING_EXPAND_NOTIFICATION_PANEL,
    };
    opts->mouse_bindings.pri = forward;
    opts->mouse_bindings.sec = sec;

    return true;
}

bool sc_ui_init(SDL_Window *window, SDL_Renderer *renderer,
                struct sc_controller *controller,
                const struct scrcpy_options *opts) {
    if (!window || !renderer) return false;
    g_ui = UiState{};
    g_ui.window = window;
    g_ui.renderer = renderer;
    g_ui.controller = controller;
    g_ui.dex_mode = opts ? opts->dex_mode : false;
    g_ui.show_sidebar = !g_ui.dex_mode; // Gaming Mode only; native DeX stays unobstructed
    g_ui.screen_power_on = opts ? !opts->turn_screen_off : true;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    g_ui.cfg = dex_km::load_ui_config();
    load_native_fonts(g_ui.fonts, SDL_GetWindowPixelDensity(window));
    apply_native_theme(g_ui.cfg.light_theme, g_ui.cfg.accent_palette, window);

    if (!ImGui_ImplSDL3_InitForSDLRenderer(window, renderer)) {
        ImGui::DestroyContext();
        return false;
    }
    if (!ImGui_ImplSDLRenderer3_Init(renderer)) {
        ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
        return false;
    }

    refresh_profiles();
    if (g_launch_gaming_mode) {
        dex_km::KeymapperEngine::instance().set_enabled(true);
        int L = g_ui.cfg.language;
        g_ui.toast_msg = tr(L,
            "Gaming Mode: ~ Aim Lock  |  F1 Chat  |  F11 Fullscreen  |  Ctrl+Shift+H HUD",
            "Mode Gaming: ~ Aim Lock  |  F1 Chat  |  F11 Layar Penuh  |  Ctrl+Shift+H HUD");
        g_ui.toast_until_ms = SDL_GetTicks() + 4200;
    }

    g_ui.initialized = true;
    return true;
}

static bool is_point_in_sidebar(float mx, float my) {
    if (!g_ui.show_sidebar || !g_ui.window) return false;
    int ww = 0, wh = 0;
    SDL_GetWindowSize(g_ui.window, &ww, &wh);
    if (ww <= 0 || wh <= 0) return false;
    if (!g_ui.sidebar_collapsed) {
        return mx >= static_cast<float>(ww - kSidebarWidth);
    }
    float ty = static_cast<float>(wh) * 0.5f - 22.0f;
    return mx >= static_cast<float>(ww - 16) && my >= ty && my <= ty + 44.0f;
}

bool sc_ui_process_event(const SDL_Event *event) {
    if (!g_ui.initialized || !event) return false;

    // MSI App Player-style global gaming shortcuts (active even during Aim Lock)
    if (!g_ui.dex_mode && !g_ui.editor.is_open() &&
        event->type == SDL_EVENT_KEY_DOWN && !event->key.repeat) {
        bool ctrl = (event->key.mod & SDL_KMOD_CTRL) != 0;
        bool shift = (event->key.mod & SDL_KMOD_SHIFT) != 0;
        if (event->key.key == SDLK_F11 && !ctrl && !shift) {
            g_ui.pending_toggle_fullscreen = true;
            g_ui.layout_dirty = true;
            g_ui.ui_dirty = true;
            return true;
        }
        if (ctrl && shift && event->key.key == SDLK_H) {
            g_ui.cfg.show_overlay = !g_ui.cfg.show_overlay;
            dex_km::save_ui_config(g_ui.cfg);
            show_toast(g_ui.cfg.show_overlay
                ? tr(g_ui.cfg.language, "On-screen controls: ON", "HUD Kontrol: AKTIF")
                : tr(g_ui.cfg.language, "On-screen controls: OFF", "HUD Kontrol: MATI"));
            g_ui.ui_dirty = true;
            return true;
        }
        if (ctrl && shift && event->key.key == SDLK_S) {
            g_ui.pending_screenshot = true;
            g_ui.ui_dirty = true;
            return true;
        }
    }

    // During FPS Aim Lock (relative mouse mode), 100% of input belongs to KeymapperEngine
    // so hidden cursor positions over the sidebar/popovers never hijack clicks or camera motion.
    if (!g_ui.editor.is_open() && dex_km::KeymapperEngine::instance().mouse_locked()) {
        g_ui.show_km_popover = false;
        g_ui.show_settings_modal = false;
        return false;
    }

    ImGui_ImplSDL3_ProcessEvent(event);

    if (g_ui.editor.is_open()) {
        if (g_ui.editor.process_event(*event)) {
            g_ui.ui_dirty = true;
            return true;
        }
    }

    ImGuiIO &io = ImGui::GetIO();
    switch (event->type) {
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            bool in_sb = is_point_in_sidebar(event->button.x, event->button.y);
            bool cap = io.WantCaptureMouse || g_ui.editor.is_open() || in_sb;
            if (cap) g_ui.ui_dirty = true;
            return cap;
        }
        case SDL_EVENT_MOUSE_MOTION: {
            bool in_sb = is_point_in_sidebar(event->motion.x, event->motion.y);
            bool cap = io.WantCaptureMouse || g_ui.editor.is_open() || in_sb;
            if (cap || g_ui.was_hovering_ui) {
                g_ui.ui_dirty = true;
            }
            g_ui.was_hovering_ui = cap;
            return cap;
        }
        case SDL_EVENT_MOUSE_WHEEL: {
            float mx = 0.0f, my = 0.0f;
            SDL_GetMouseState(&mx, &my);
            bool in_sb = is_point_in_sidebar(mx, my);
            bool cap = io.WantCaptureMouse || g_ui.editor.is_open() || in_sb;
            if (cap) g_ui.ui_dirty = true;
            return cap;
        }
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
        case SDL_EVENT_TEXT_INPUT: {
            bool cap = io.WantCaptureKeyboard || g_ui.editor.is_open();
            if (cap) g_ui.ui_dirty = true;
            return cap;
        }
        default:
            return false;
    }
}

void sc_ui_render(const SDL_FRect *video_rect, struct sc_size frame_size, float fps) {
    if (!g_ui.initialized || !g_ui.renderer || g_ui.in_render) return;
    g_ui.in_render = true;
    g_ui.ui_dirty = false;

    if (g_ui.warmup_frames > 0) {
        --g_ui.warmup_frames;
    }

    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();

    ImGuiIO &io = ImGui::GetIO();
    float fb_sx = io.DisplayFramebufferScale.x > 0.0f ? io.DisplayFramebufferScale.x : 1.0f;
    float fb_sy = io.DisplayFramebufferScale.y > 0.0f ? io.DisplayFramebufferScale.y : 1.0f;
    SDL_FRect vrect = video_rect
        ? SDL_FRect{video_rect->x / fb_sx, video_rect->y / fb_sy,
                    video_rect->w / fb_sx, video_rect->h / fb_sy}
        : SDL_FRect{0, 0, io.DisplaySize.x, io.DisplaySize.y};
    bool is_fullscreen = (SDL_GetWindowFlags(g_ui.window) & SDL_WINDOW_FULLSCREEN) != 0;
    auto &km = dex_km::KeymapperEngine::instance();

    if (g_ui.pending_screenshot) {
        g_ui.pending_screenshot = false;
        SDL_FRect px_rect = video_rect ? *video_rect : SDL_FRect{0, 0, 0, 0};
        take_screenshot(px_rect);
    }

    // 1. Keymap HUD Overlay + Center Crosshair (Gaming Mode)
    if (km.enabled() && g_ui.cfg.show_overlay && !g_ui.editor.is_open()) {
        dex_km::render_keymap_overlay(km.profile(), vrect, g_ui.cfg.overlay_opacity,
                                      km.mouse_locked(), g_ui.cfg.accent_palette,
                                      km.user_paused(), g_ui.cfg.language);
    }
    if (!g_ui.dex_mode && g_ui.cfg.show_crosshair && !g_ui.editor.is_open()) {
        dex_km::render_crosshair(vrect, g_ui.cfg);
    }

    // 2. Visual Drag-and-Drop Keymap Editor
    if (g_ui.editor.is_open()) {
        float logical_sb = (!g_ui.show_sidebar || g_ui.sidebar_collapsed) ? 0.0f : static_cast<float>(kSidebarWidth);
        g_ui.editor.render(vrect, logical_sb, g_ui.cfg,
                           [&](const dex_km::KeyMapProfile &saved) {
                               km.set_profile(saved);
                               g_ui.cfg.active_profile = saved.name;
                               dex_km::save_ui_config(g_ui.cfg);
                               refresh_profiles();
                               show_toast(std::string(tr(g_ui.cfg.language, "Saved profile ", "Profil tersimpan ")) + saved.name);
                           },
                           [&](const std::string &deleted_name) {
                               if (g_ui.cfg.active_profile == deleted_name) {
                                   g_ui.cfg.active_profile.clear();
                               }
                               refresh_profiles();
                               dex_km::save_ui_config(g_ui.cfg);
                               show_toast(std::string(tr(g_ui.cfg.language, "Deleted profile ", "Profil dihapus ")) + deleted_name);
                           });
    }

    // 3. MSI App Player-style Collapsible Right Sidebar (Gaming Mode only)
    if (!g_ui.show_sidebar) {
        // Native Samsung DeX Mode: unobstructed desktop
    } else if (g_ui.sidebar_collapsed) {
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - 16.0f, io.DisplaySize.y * 0.5f - 22.0f));
        ImGui::SetNextWindowSize(ImVec2(16.0f, 44.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 4.0f);
        ImVec4 tab_bg = ImGui::ColorConvertU32ToFloat4(g_theme.rail_bg);
        tab_bg.w = 0.88f;
        ImGui::PushStyleColor(ImGuiCol_WindowBg, tab_bg);
        ImGuiWindowFlags f = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoSavedSettings;
        if (ImGui::Begin("##SidebarTab", nullptr, f)) {
            ImVec2 p = ImGui::GetCursorScreenPos();
            if (ImGui::InvisibleButton("##ExpandSb", ImVec2(16, 44))) {
                g_ui.sidebar_collapsed = false;
                g_ui.layout_dirty = true;
            }
            bool hov = ImGui::IsItemHovered();
            ImDrawList *tdl = ImGui::GetWindowDrawList();
            tdl->AddRectFilled(ImVec2(p.x + 13.5f, p.y + 8.0f), ImVec2(p.x + 16.0f, p.y + 36.0f),
                               hov ? g_theme.accent_hov : g_theme.accent, 2.0f);
            draw_icon(tdl, g_ui.fonts.icons, VecIcon::Expand,
                      ImVec2(p.x + 7.0f, p.y + 22.0f), 11.5f,
                      hov ? g_theme.accent_hov : g_theme.icon_muted);
            if (hov) ImGui::SetTooltip("%s", tr(g_ui.cfg.language, "Show Sidebar", "Tampilkan Sidebar"));
        }
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
    } else {
        float sb_x = io.DisplaySize.x - kSidebarWidth;
        float sb_h = io.DisplaySize.y;
        ImGui::SetNextWindowPos(ImVec2(sb_x, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(static_cast<float>(kSidebarWidth), sb_h));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(4.0f, 6.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 3.0f));
        ImU32 msi_bg = g_theme.light ? g_theme.rail_bg : IM_COL32(16, 17, 22, 255);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::ColorConvertU32ToFloat4(msi_bg));
        ImGuiWindowFlags f = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar;

        if (ImGui::Begin("##RightSidebar", nullptr, f)) {
            ImDrawList *dl = ImGui::GetWindowDrawList();
            // Subtle left border + MSI gaming accent top stripe
            dl->AddLine(ImVec2(sb_x, 0.0f), ImVec2(sb_x, sb_h), g_theme.card_rim, 1.0f);
            dl->AddRectFilled(ImVec2(sb_x + 1.0f, 0.0f), ImVec2(sb_x + kSidebarWidth, 2.5f), g_theme.accent);

            auto sb_divider = [&]() {
                ImVec2 cp = ImGui::GetCursorScreenPos();
                dl->AddLine(ImVec2(sb_x + 9.0f, cp.y + 3.0f),
                            ImVec2(sb_x + kSidebarWidth - 9.0f, cp.y + 3.0f),
                            g_theme.card_rim, 1.0f);
                ImGui::Dummy(ImVec2(0.0f, 7.0f));
            };

            auto sb_icon_btn = [&](const char *id, VecIcon icon, const char *tip, bool active = false) -> bool {
                ImVec2 p = ImGui::GetCursorScreenPos();
                const float bw = static_cast<float>(kSidebarWidth) - 8.0f;
                const float bh = 30.0f;
                bool clicked = ImGui::InvisibleButton(id, ImVec2(bw, bh));
                bool hov = ImGui::IsItemHovered();
                bool held = ImGui::IsItemActive();
                float ht = animate_id(g_ui.anim_state, ImGui::GetItemID(), hov ? 1.0f : 0.0f);

                ImVec2 f0(p.x, p.y);
                ImVec2 f1(p.x + bw, p.y + bh);

                if (active) {
                    ImVec4 ac4 = ImGui::ColorConvertU32ToFloat4(g_theme.accent);
                    ac4.w = held ? 0.34f : (0.18f + 0.10f * ht);
                    dl->AddRectFilled(f0, f1, ImGui::ColorConvertFloat4ToU32(ac4), 5.0f);
                    // Iconic MSI App Player / BlueStacks side active indicator bar
                    dl->AddRectFilled(ImVec2(sb_x + kSidebarWidth - 2.5f, f0.y + 5.0f),
                                      ImVec2(sb_x + kSidebarWidth, f1.y - 5.0f),
                                      g_theme.accent_hov, 1.5f);
                } else if (ht > 0.02f || held) {
                    ImU32 hbg = held ? g_theme.ctrl_hov : lerp_col(msi_bg, g_theme.ctrl_bg, ht);
                    dl->AddRectFilled(f0, f1, hbg, 5.0f);
                }

                ImVec2 ic(p.x + bw * 0.5f, p.y + bh * 0.5f);
                ImU32 icol = active ? g_theme.accent_hov
                                    : lerp_col(g_theme.icon_muted, g_theme.text_pri, ht);
                draw_icon(dl, g_ui.fonts.icons, icon, ic, 14.5f, icol);

                if (hov) ImGui::SetTooltip("%s", tip);
                return clicked;
            };

            int L = g_ui.cfg.language;

            // Group 1: Display & Volume (Top, matching MSI App Player)
            if (sb_icon_btn("##SbFs", VecIcon::Fullscreen,
                            tr(L, "Toggle Fullscreen (F11)", "Layar Penuh (F11)"), is_fullscreen)) {
                g_ui.pending_toggle_fullscreen = true;
                g_ui.layout_dirty = true;
            }
            if (sb_icon_btn("##SbVu", VecIcon::VolUp, tr(L, "Volume Up", "Volume Naik"))) {
                send_keycode(AKEYCODE_VOLUME_UP);
            }
            if (sb_icon_btn("##SbVd", VecIcon::VolDown, tr(L, "Volume Down", "Volume Turun"))) {
                send_keycode(AKEYCODE_VOLUME_DOWN);
            }
            sb_divider();

            // Group 2: Game Controls, HUD Toggle, Editor, Screenshot, Screen Power, Hide
            if (sb_icon_btn("##SbKm", VecIcon::Keymap,
                            tr(L, "Game Controls (F1 Pause)", "Kontrol Game (F1 Jeda)"),
                            km.enabled() || g_ui.show_km_popover)) {
                g_ui.show_km_popover = !g_ui.show_km_popover;
            }
            if (sb_icon_btn("##SbHud", VecIcon::Eye,
                            tr(L, "On-Screen Controls (Ctrl+Shift+H)", "HUD Kontrol (Ctrl+Shift+H)"),
                            km.enabled() && g_ui.cfg.show_overlay)) {
                g_ui.cfg.show_overlay = !g_ui.cfg.show_overlay;
                dex_km::save_ui_config(g_ui.cfg);
            }
            if (sb_icon_btn("##SbEd", VecIcon::Edit,
                            tr(L, "Controls Editor", "Editor Kontrol"), g_ui.editor.is_open())) {
                g_ui.show_km_popover = false;
                if (g_ui.editor.is_open()) {
                    g_ui.editor.close();
                } else {
                    g_ui.editor.open(km.profile());
                }
            }
            if (sb_icon_btn("##SbSc", VecIcon::Camera,
                            tr(L, "Screenshot (Ctrl+Shift+S)", "Tangkapan Layar (Ctrl+Shift+S)"))) {
                SDL_FRect px_rect = video_rect ? *video_rect : SDL_FRect{0, 0, 0, 0};
                take_screenshot(px_rect);
            }
            if (sb_icon_btn("##SbPw", VecIcon::Power,
                            g_ui.screen_power_on ? tr(L, "Turn Phone Screen Off", "Matikan Layar HP")
                                                 : tr(L, "Turn Phone Screen On", "Nyalakan Layar HP"),
                            !g_ui.screen_power_on)) {
                send_display_power(!g_ui.screen_power_on);
            }
            if (sb_icon_btn("##SbCol", VecIcon::Collapse,
                            tr(L, "Hide Sidebar", "Sembunyikan Sidebar"))) {
                g_ui.sidebar_collapsed = true;
                g_ui.layout_dirty = true;
            }

            // Group 3: Pinned Bottom (Live FPS badge + Back / Home / Recent Apps / Settings)
            const float bottom_block_h = (fps > 0.0f ? 22.0f : 0.0f) + 7.0f + 4.0f * 33.0f + 4.0f;
            float cur_y = ImGui::GetCursorPosY();
            float target_y = sb_h - bottom_block_h;
            if (target_y > cur_y + 4.0f) {
                ImGui::SetCursorPosY(target_y);
            } else {
                sb_divider();
            }

            if (fps > 0.0f) {
                char fps_txt[16];
                std::snprintf(fps_txt, sizeof(fps_txt), "%.0f", fps);
                ImGui::PushFont(g_ui.fonts.small);
                ImVec2 fsz = ImGui::CalcTextSize(fps_txt);
                ImVec2 fp = ImGui::GetCursorScreenPos();
                float pill_w = static_cast<float>(kSidebarWidth) - 10.0f;
                ImVec2 p0(sb_x + 5.0f, fp.y);
                ImVec2 p1(sb_x + 5.0f + pill_w, fp.y + 18.0f);
                dl->AddRectFilled(p0, p1, g_theme.ctrl_bg, 4.0f);
                ImU32 fcol = (fps >= 55.0f) ? IM_COL32(34, 197, 94, 255)
                                            : (fps >= 30.0f ? IM_COL32(251, 191, 36, 255)
                                                            : IM_COL32(239, 68, 68, 255));
                dl->AddText(ImVec2(p0.x + (pill_w - fsz.x) * 0.5f, p0.y + (18.0f - fsz.y) * 0.5f), fcol, fps_txt);
                ImGui::PopFont();
                ImGui::Dummy(ImVec2(0.0f, 20.0f));
            }
            sb_divider();

            if (sb_icon_btn("##SbBack", VecIcon::Back, tr(L, "Back", "Kembali"))) {
                send_keycode(AKEYCODE_BACK);
            }
            if (sb_icon_btn("##SbHome", VecIcon::Home, "Home")) {
                send_keycode(AKEYCODE_HOME);
            }
            if (sb_icon_btn("##SbRec", VecIcon::Switcher, tr(L, "Recent Apps", "Aplikasi Terbaru"))) {
                send_keycode(AKEYCODE_APP_SWITCH);
            }
            if (sb_icon_btn("##SbSt", VecIcon::Settings, tr(L, "Session Info", "Info Sesi"), g_ui.show_settings_modal)) {
                g_ui.show_settings_modal = !g_ui.show_settings_modal;
            }
        }
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(4);
    }

    // 4. Keymapper Popover
    if (g_ui.show_km_popover) {
        int L = g_ui.cfg.language;
        float logical_sb = (!g_ui.show_sidebar || g_ui.sidebar_collapsed) ? 26.0f : static_cast<float>(kSidebarWidth);
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - logical_sb - 266.0f, 72.0f), ImGuiCond_Appearing);
        ImGui::SetNextWindowSize(ImVec2(256.0f, 0.0f), ImGuiCond_Always);
        if (ImGui::Begin("Keymapper", &g_ui.show_km_popover, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse)) {
            bool en = km.enabled();
            ImGui::Text("%s", tr(L, "Enable keymapper", "Aktifkan keymapper"));
            ImGui::SameLine(200.0f);
            if (draw_native_switch("##KmEnableSw", &en, g_ui.anim_state)) {
                km.set_enabled(en);
            }
            if (en) {
                ImGui::TextDisabled("%s", tr(L, "Chat pause: F1 or Ctrl+~", "Jeda chat: F1 atau Ctrl+~"));
                if (km.user_paused()) {
                    if (draw_action_button("##KmResumeBtn", tr(L, "Resume keymapper", "Lanjutkan keymapper"),
                                           ImVec2(224.0f, 26.0f), false, g_ui.fonts.small, g_ui.anim_state)) {
                        km.set_user_paused(false);
                    }
                }
            }

            ImGui::Spacing();
            ImGui::TextDisabled("%s", tr(L, "Profile", "Profil"));
            std::string cur = (g_ui.selected_profile_idx >= 0 &&
                               g_ui.selected_profile_idx < static_cast<int>(g_ui.profile_files.size()))
                                  ? dex_km::path_to_utf8(dex_km::path_from_utf8(g_ui.profile_files[g_ui.selected_profile_idx]).stem())
                                  : "(none)";
            ImGui::SetNextItemWidth(-1);
            if (ImGui::BeginCombo("##KmProfile", cur.c_str())) {
                for (int i = 0; i < static_cast<int>(g_ui.profile_files.size()); ++i) {
                    std::string stem = dex_km::path_to_utf8(dex_km::path_from_utf8(g_ui.profile_files[i]).stem());
                    if (ImGui::Selectable(stem.c_str(), i == g_ui.selected_profile_idx)) {
                        g_ui.selected_profile_idx = i;
                        dex_km::KeyMapProfile p;
                        if (dex_km::load_profile(g_ui.profile_files[i], p)) {
                            km.set_profile(p);
                            g_ui.cfg.active_profile = stem;
                            dex_km::save_ui_config(g_ui.cfg);
                        }
                    }
                }
                ImGui::EndCombo();
            }

            ImGui::Spacing();
            ImGui::Text("%s", tr(L, "On-screen controls", "Tampilkan HUD"));
            ImGui::SameLine(200.0f);
            if (draw_native_switch("##KmOverlaySw", &g_ui.cfg.show_overlay, g_ui.anim_state)) {
                dex_km::save_ui_config(g_ui.cfg);
            }
            int opacity_pct = static_cast<int>(std::lround(std::clamp(g_ui.cfg.overlay_opacity, 0.0f, 1.0f) * 100.0f));
            ImGui::SetNextItemWidth(-1);
            if (ImGui::SliderInt("##HudOpacity", &opacity_pct, 0, 100, tr(L, "Opacity: %d%%", "Opasitas: %d%%"))) {
                g_ui.cfg.overlay_opacity = static_cast<float>(opacity_pct) / 100.0f;
                dex_km::save_ui_config(g_ui.cfg);
            }

            ImGui::Spacing();
            ImGui::Text("%s", tr(L, "Center crosshair", "Crosshair tengah"));
            ImGui::SameLine(200.0f);
            if (draw_native_switch("##KmCrosshairSw", &g_ui.cfg.show_crosshair, g_ui.anim_state)) {
                dex_km::save_ui_config(g_ui.cfg);
            }

            ImGui::Spacing();
            if (draw_action_button("##EditKmBtn", tr(L, "Controls Editor", "Editor Kontrol"), ImVec2(224.0f, 32.0f), true, g_ui.fonts.semibold, g_ui.anim_state)) {
                g_ui.show_km_popover = false;
                g_ui.editor.open(km.profile());
            }
        }
        ImGui::End();
    }

    // 5. Session Info Modal
    if (g_ui.show_settings_modal) {
        int L = g_ui.cfg.language;
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f - 140.0f, io.DisplaySize.y * 0.5f - 90.0f), ImGuiCond_Appearing);
        ImGui::SetNextWindowSize(ImVec2(280.0f, 0.0f), ImGuiCond_Always);
        if (ImGui::Begin(tr(L, "Session Info", "Info Sesi"), &g_ui.show_settings_modal, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse)) {
            ImGui::Text("Mode: %s", g_ui.dex_mode ? "Samsung DeX" : "Gaming");
            ImGui::Text("Stream: %ux%u", frame_size.width, frame_size.height);
            if (fps > 0.0f) ImGui::Text("FPS: %.1f", fps);
            ImGui::Text("Keymapper: %s", km.enabled() ? tr(L, "On", "Aktif") : tr(L, "Off", "Mati"));
            ImGui::Spacing();
            if (draw_action_button("##ModalPwBtn",
                                   g_ui.screen_power_on ? tr(L, "Turn off phone screen", "Matikan layar HP")
                                                        : tr(L, "Turn on phone screen", "Nyalakan layar HP"),
                                   ImVec2(248.0f, 32.0f), false, g_ui.fonts.body, g_ui.anim_state)) {
                send_display_power(!g_ui.screen_power_on);
            }
            ImGui::Spacing();
            if (draw_action_button("##ModalScDirBtn", tr(L, "Open screenshots folder", "Buka folder screenshot"),
                                   ImVec2(248.0f, 30.0f), false, g_ui.fonts.body, g_ui.anim_state)) {
                open_screenshots_dir();
            }
            ImGui::Spacing();
            if (draw_action_button("##ModalLauncherBtn", tr(L, "Back to Launcher", "Kembali ke Launcher"),
                                   ImVec2(248.0f, 30.0f), false, g_ui.fonts.body, g_ui.anim_state)) {
                g_return_to_launcher = true;
                g_ui.show_settings_modal = false;
                SDL_Event q{};
                q.type = SDL_EVENT_QUIT;
                SDL_PushEvent(&q);
            }
        }
        ImGui::End();
    }

    // 6. Toast notification
    if (!g_ui.toast_msg.empty() && SDL_GetTicks() < g_ui.toast_until_ms) {
        ImDrawList *dl = ImGui::GetForegroundDrawList();
        ImVec2 sz = ImGui::CalcTextSize(g_ui.toast_msg.c_str());
        float x = vrect.x + 14.0f;
        float y = vrect.y + vrect.h - sz.y - 20.0f;
        dl->AddRectFilled(ImVec2(x - 10, y - 5), ImVec2(x + sz.x + 10, y + sz.y + 5), g_theme.card_bg, 6.0f);
        dl->AddRect(ImVec2(x - 10, y - 5), ImVec2(x + sz.x + 10, y + sz.y + 5), g_theme.card_rim, 6.0f, 0, 1.0f);
        dl->AddText(ImVec2(x, y), g_theme.text_pri, g_ui.toast_msg.c_str());
    }

    ImGui::Render();
    SDL_SetRenderClipRect(g_ui.renderer, nullptr);
    SDL_SetRenderViewport(g_ui.renderer, nullptr);
    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), g_ui.renderer);
    g_ui.in_render = false;
}

void sc_ui_destroy(void) {
    if (!g_ui.initialized) return;
    g_ui.editor.close();
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    g_ui.initialized = false;
    g_ui.in_render = false;
    g_ui.window = nullptr;
    g_ui.renderer = nullptr;
    g_ui.controller = nullptr;
}

int sc_ui_get_sidebar_width(void) {
    if (!g_ui.initialized || !g_ui.show_sidebar || g_ui.sidebar_collapsed) return 0;
    float scale = 1.0f;
    if (g_ui.window && g_ui.renderer) {
        int ww = 0, wh = 0, rw = 0, rh = 0;
        SDL_GetWindowSize(g_ui.window, &ww, &wh);
        SDL_GetCurrentRenderOutputSize(g_ui.renderer, &rw, &rh);
        if (ww > 0 && rw > 0) {
            scale = static_cast<float>(rw) / static_cast<float>(ww);
        }
    }
    return static_cast<int>(static_cast<float>(kSidebarWidth) * scale + 0.5f);
}

bool sc_ui_consume_layout_dirty(void) {
    bool d = g_ui.layout_dirty;
    g_ui.layout_dirty = false;
    return d;
}

bool sc_ui_consume_fullscreen_toggle(void) {
    bool f = g_ui.pending_toggle_fullscreen;
    g_ui.pending_toggle_fullscreen = false;
    return f;
}

bool sc_ui_needs_redraw(void) {
    if (!g_ui.initialized) return false;
    return g_ui.ui_dirty || g_ui.warmup_frames > 0 ||
           g_ui.editor.is_open() || g_ui.show_km_popover || g_ui.show_settings_modal ||
           dex_km::KeymapperEngine::instance().has_active_tasks() ||
           (!g_ui.toast_msg.empty() && SDL_GetTicks() < g_ui.toast_until_ms);
}

bool sc_ui_get_log_path(char *buf, size_t size) {
    if (!buf || size == 0) {
        return false;
    }
    std::string p = dex_km::path_to_utf8(dex_km::get_exe_dir_path() / "jessicadex.log");
    if (p.empty() || p.size() >= size) {
        return false;
    }
    std::memcpy(buf, p.c_str(), p.size() + 1);
    return true;
}

void sc_ui_notify_display_power(bool on) {
    if (g_ui.initialized) {
        g_ui.screen_power_on = on;
        g_ui.ui_dirty = true;
    }
}

bool sc_ui_consume_return_to_launcher(void) {
    bool ret = g_return_to_launcher;
    g_return_to_launcher = false;
    return ret;
}

}

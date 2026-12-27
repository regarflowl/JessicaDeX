#include "ui_theme.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>

#ifdef _WIN32
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace dex_ui {

bool g_launch_gaming_mode = false;
ThemeColors g_theme;

float lerp_f(float a, float b, float t) {
    return a + (b - a) * t;
}

ImU32 lerp_col(ImU32 c0, ImU32 c1, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    ImVec4 a = ImGui::ColorConvertU32ToFloat4(c0);
    ImVec4 b = ImGui::ColorConvertU32ToFloat4(c1);
    return ImGui::ColorConvertFloat4ToU32(ImVec4(
        lerp_f(a.x, b.x, t), lerp_f(a.y, b.y, t),
        lerp_f(a.z, b.z, t), lerp_f(a.w, b.w, t)));
}

float animate_id(std::unordered_map<ImGuiID, float> &map, ImGuiID id, float target, float speed) {
    float &val = map[id];
    float dt = std::clamp(ImGui::GetIO().DeltaTime * speed, 0.0f, 1.0f);
    val = lerp_f(val, target, dt > 0.0f ? dt : 1.0f);
    return val;
}

void load_native_fonts(FontSet &out, float dpi_scale) {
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

void sync_win_titlebar_theme(SDL_Window *win, bool light) {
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
        if (h) fn = reinterpret_cast<DwmSetAttrFn>(reinterpret_cast<void *>(GetProcAddress(h, "DwmSetWindowAttribute")));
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

void apply_native_theme(bool light, int accent_idx, SDL_Window *win) {
    accent_idx = std::clamp(accent_idx, 0, 4);
    const auto &ac = kAccents[accent_idx];
    g_theme.light = light;
    g_theme.accent_idx = accent_idx;
    g_theme.accent     = ImGui::ColorConvertFloat4ToU32(ac.base);
    g_theme.accent_hov = ImGui::ColorConvertFloat4ToU32(ac.hover);
    g_theme.accent_act = ImGui::ColorConvertFloat4ToU32(ac.active);
    g_theme.accent_soft = ImGui::ColorConvertFloat4ToU32(
        ImVec4(ac.base.x, ac.base.y, ac.base.z, light ? 0.14f : 0.20f));
    g_theme.accent_ring = ImGui::ColorConvertFloat4ToU32(
        ImVec4(ac.hover.x, ac.hover.y, ac.hover.z, light ? 0.45f : 0.50f));

    if (light) ImGui::StyleColorsLight();
    else       ImGui::StyleColorsDark();

    ImGuiStyle &st = ImGui::GetStyle();
    st.WindowRounding    = kRadiusMd;
    st.ChildRounding     = kRadiusSm;
    st.FrameRounding     = kRadiusSm;
    st.PopupRounding     = kRadiusMd;
    st.GrabRounding      = kRadiusSm;
    st.ScrollbarRounding = kRadiusSm;
    st.WindowBorderSize  = 1.0f;
    st.FrameBorderSize   = 1.0f;
    st.WindowPadding     = ImVec2(16.0f, 14.0f);
    st.FramePadding      = ImVec2(10.0f, 6.0f);
    st.ItemSpacing       = ImVec2(8.0f, 6.0f);
    st.ScrollbarSize     = 8.0f;

    ImVec4 *c = st.Colors;
    if (!light) {
        g_theme.canvas_bg     = IM_COL32(22, 23, 27, 255);
        g_theme.rail_bg       = IM_COL32(17, 18, 22, 255);
        g_theme.card_bg       = IM_COL32(27, 29, 35, 255);
        g_theme.dev_card_bg   = IM_COL32(23, 25, 31, 255);
        g_theme.ctrl_bg       = IM_COL32(30, 32, 39, 255);
        g_theme.ctrl_hov      = IM_COL32(42, 46, 58, 255);
        g_theme.seg_track     = IM_COL32(16, 17, 20, 255);
        g_theme.seg_sel       = IM_COL32(42, 45, 55, 255);
        g_theme.seg_hov       = IM_COL32(26, 28, 34, 255);
        g_theme.rail_sel      = IM_COL32(31, 34, 43, 255);
        g_theme.rail_hov      = IM_COL32(25, 27, 34, 255);
        g_theme.text_pri      = IM_COL32(244, 245, 247, 255);
        g_theme.text_sec      = IM_COL32(186, 190, 200, 255);
        g_theme.text_muted    = IM_COL32(125, 131, 145, 255);
        g_theme.icon_muted    = IM_COL32(168, 174, 186, 255);
        g_theme.card_rim      = IM_COL32(56, 62, 76, 200);
        g_theme.divider       = IM_COL32(40, 44, 54, 255);
        g_theme.top_hi        = IM_COL32(255, 255, 255, 34);
        g_theme.shadow_outer  = IM_COL32(0, 0, 0, 72);
        g_theme.shadow_inner  = IM_COL32(0, 0, 0, 125);
        g_theme.bevel_top     = IM_COL32(255, 255, 255, 36);
        g_theme.bevel_bot     = IM_COL32(0, 0, 0, 115);
        g_theme.switch_off    = IM_COL32(34, 37, 46, 255);
        g_theme.switch_off_bd = IM_COL32(52, 56, 68, 255);
        g_theme.success_vec   = ImVec4(0.204f, 0.827f, 0.451f, 1.0f);
        g_theme.warning_vec   = ImVec4(0.961f, 0.722f, 0.220f, 1.0f);
        g_theme.danger_vec    = ImVec4(0.957f, 0.431f, 0.369f, 1.0f);
        g_theme.success       = ImGui::ColorConvertFloat4ToU32(g_theme.success_vec);
        g_theme.warning       = ImGui::ColorConvertFloat4ToU32(g_theme.warning_vec);
        g_theme.danger        = ImGui::ColorConvertFloat4ToU32(g_theme.danger_vec);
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
        g_theme.canvas_bg     = IM_COL32(234, 237, 243, 255);
        g_theme.rail_bg       = IM_COL32(220, 225, 235, 255);
        g_theme.card_bg       = IM_COL32(255, 255, 255, 255);
        g_theme.dev_card_bg   = IM_COL32(208, 214, 226, 255);
        g_theme.ctrl_bg       = IM_COL32(210, 216, 228, 255);
        g_theme.ctrl_hov      = IM_COL32(194, 201, 216, 255);
        g_theme.seg_track     = IM_COL32(223, 227, 236, 255);
        g_theme.seg_sel       = IM_COL32(255, 255, 255, 255);
        g_theme.seg_hov       = IM_COL32(236, 239, 246, 255);
        g_theme.rail_sel      = IM_COL32(255, 255, 255, 255);
        g_theme.rail_hov      = IM_COL32(232, 236, 244, 255);
        g_theme.text_pri      = IM_COL32(17, 20, 28, 255);
        g_theme.text_sec      = IM_COL32(52, 59, 74, 255);
        g_theme.text_muted    = IM_COL32(88, 97, 116, 255);
        g_theme.icon_muted    = IM_COL32(68, 76, 94, 255);
        g_theme.card_rim      = IM_COL32(184, 192, 208, 255);
        g_theme.divider       = IM_COL32(196, 203, 217, 255);
        g_theme.top_hi        = IM_COL32(255, 255, 255, 245);
        g_theme.shadow_outer  = IM_COL32(18, 26, 46, 22);
        g_theme.shadow_inner  = IM_COL32(18, 26, 46, 42);
        g_theme.bevel_top     = IM_COL32(255, 255, 255, 235);
        g_theme.bevel_bot     = IM_COL32(148, 158, 178, 120);
        g_theme.switch_off    = IM_COL32(182, 190, 205, 255);
        g_theme.switch_off_bd = IM_COL32(156, 165, 182, 255);
        g_theme.success_vec   = ImVec4(0.055f, 0.506f, 0.255f, 1.0f);
        g_theme.warning_vec   = ImVec4(0.678f, 0.376f, 0.020f, 1.0f);
        g_theme.danger_vec    = ImVec4(0.753f, 0.149f, 0.149f, 1.0f);
        g_theme.success       = ImGui::ColorConvertFloat4ToU32(g_theme.success_vec);
        g_theme.warning       = ImGui::ColorConvertFloat4ToU32(g_theme.warning_vec);
        g_theme.danger        = ImGui::ColorConvertFloat4ToU32(g_theme.danger_vec);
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

void draw_raised_box(ImDrawList *dl, ImVec2 p0, ImVec2 p1, ImU32 fill, float radius,
                     ImU32 border, float elevation) {
    if (elevation > 0.05f) {
        float dy1 = 2.0f * elevation;
        float dy2 = 4.0f * elevation;
        float sp2 = 1.5f * elevation;
        // Soft multi-step offset drop shadow
        dl->AddRectFilled(ImVec2(p0.x - sp2 * 0.4f, p0.y + dy2 * 0.6f),
                          ImVec2(p1.x + sp2 * 0.4f, p1.y + dy2),
                          g_theme.shadow_outer, radius + 1.0f);
        dl->AddRectFilled(ImVec2(p0.x, p0.y + dy1 * 0.6f),
                          ImVec2(p1.x, p1.y + dy1),
                          g_theme.shadow_inner, radius);
    }
    // Main raised surface
    dl->AddRectFilled(p0, p1, fill, radius);
    // 3D top specular highlight + bottom depth bevel
    float inset = std::min(radius, (p1.x - p0.x) * 0.25f);
    if (p1.x - p0.x > inset * 2.0f + 2.0f) {
        dl->AddLine(ImVec2(p0.x + inset, p0.y + 1.0f),
                    ImVec2(p1.x - inset, p0.y + 1.0f), g_theme.bevel_top, 1.0f);
        dl->AddLine(ImVec2(p0.x + inset, p1.y - 1.0f),
                    ImVec2(p1.x - inset, p1.y - 1.0f), g_theme.bevel_bot, 1.0f);
    }
    if (border != 0) {
        dl->AddRect(p0, p1, border, radius, 0, 1.0f);
    }
}

bool draw_native_switch(const char *id, bool *v, std::unordered_map<ImGuiID, float> &anims) {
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

bool draw_segmented(const char *id_prefix, const char *const *items, int count,
                    int *current, float total_w, float height) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float r = 6.0f;

    dl->AddRectFilled(p, ImVec2(p.x + total_w, p.y + height), g_theme.seg_track, r);
    // Subtle recessed inner shadow along top edge of segmented track
    dl->AddLine(ImVec2(p.x + r, p.y + 1.0f), ImVec2(p.x + total_w - r, p.y + 1.0f),
                g_theme.bevel_bot, 1.0f);
    dl->AddRect(p, ImVec2(p.x + total_w, p.y + height), g_theme.divider, r, 0, 1.0f);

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
            draw_raised_box(dl, s0, s1, g_theme.seg_sel, r - 1.5f, g_theme.card_rim, 0.7f);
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

bool draw_action_button(const char *id, const char *label, ImVec2 size, bool primary,
                        ImFont *font, std::unordered_map<ImGuiID, float> &anims) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool clicked = ImGui::InvisibleButton(id, size);
    bool hov = ImGui::IsItemHovered();
    bool held = ImGui::IsItemActive();
    float ht = animate_id(anims, ImGui::GetItemID(), hov ? 1.0f : 0.0f);

    ImDrawList *dl = ImGui::GetWindowDrawList();
    float press_y = held ? 1.0f : 0.0f;
    ImVec2 fp0(p.x, p.y + press_y);
    ImVec2 fp1(p.x + size.x, p.y + size.y + press_y);
    const float r = kRadiusSm;

    if (primary) {
        ImU32 bg = held ? g_theme.accent_act : lerp_col(g_theme.accent, g_theme.accent_hov, ht);
        draw_raised_box(dl, fp0, fp1, bg, r, g_theme.accent_ring, held ? 0.0f : 0.9f);
    } else {
        ImU32 bg = held ? g_theme.seg_track : lerp_col(g_theme.ctrl_bg, g_theme.ctrl_hov, ht);
        draw_raised_box(dl, fp0, fp1, bg, r, g_theme.card_rim, held ? 0.0f : 0.65f);
    }

    if (font) ImGui::PushFont(font);
    ImVec2 tsz = ImGui::CalcTextSize(label);
    ImU32 tcol = primary ? IM_COL32(255, 255, 255, 255) : g_theme.text_pri;
    dl->AddText(ImVec2(fp0.x + (size.x - tsz.x) * 0.5f, fp0.y + (size.y - tsz.y) * 0.5f), tcol, label);
    if (font) ImGui::PopFont();
    return clicked;
}

bool draw_icon_button(const char *id, VecIcon icon, ImVec2 size, ImFont *icon_font,
                      std::unordered_map<ImGuiID, float> &anims,
                      bool active, bool filled_idle,
                      const char *tooltip, float icon_size) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool clicked = ImGui::InvisibleButton(id, size);
    bool hov = ImGui::IsItemHovered();
    bool held = ImGui::IsItemActive();
    float ht = animate_id(anims, ImGui::GetItemID(), hov ? 1.0f : 0.0f);

    ImDrawList *dl = ImGui::GetWindowDrawList();
    float press_y = held ? 1.0f : 0.0f;
    ImVec2 fp0(p.x, p.y + press_y);
    ImVec2 fp1(p.x + size.x, p.y + size.y + press_y);

    if (active) {
        ImU32 bg = held ? lerp_col(g_theme.accent_soft, g_theme.accent, 0.35f)
                        : lerp_col(g_theme.accent_soft, g_theme.accent, 0.12f * ht);
        draw_raised_box(dl, fp0, fp1, bg, kRadiusSm, g_theme.accent_ring, held ? 0.0f : 0.7f);
    } else if (filled_idle) {
        ImU32 bg = held ? g_theme.seg_track : lerp_col(g_theme.ctrl_bg, g_theme.ctrl_hov, ht);
        draw_raised_box(dl, fp0, fp1, bg, kRadiusSm, g_theme.card_rim, held ? 0.0f : 0.65f);
    } else if (ht > 0.02f || held) {
        ImU32 bg = held ? g_theme.ctrl_hov : lerp_col(g_theme.rail_bg, g_theme.ctrl_bg, ht);
        draw_raised_box(dl, fp0, fp1, bg, kRadiusSm, g_theme.card_rim, held ? 0.0f : 0.55f * ht);
    }

    ImVec2 center(fp0.x + size.x * 0.5f, fp0.y + size.y * 0.5f);
    ImU32 icol = active ? g_theme.accent_hov
                        : lerp_col(g_theme.icon_muted, g_theme.text_pri, ht);
    draw_icon(dl, icon_font, icon, center, icon_size, icol);

    if (hov && tooltip && tooltip[0]) {
        ImGui::SetTooltip("%s", tooltip);
    }
    return clicked;
}

void draw_status_badge(ImDrawList *dl, ImFont *font, ImVec2 pos, ImVec2 size,
                       const char *text, ImU32 text_col, ImU32 bg_col, ImU32 border_col) {
    ImVec2 p1(pos.x + size.x, pos.y + size.y);
    draw_raised_box(dl, pos, p1, bg_col, kRadiusSm, border_col, 0.45f);
    if (font) ImGui::PushFont(font);
    ImVec2 tsz = ImGui::CalcTextSize(text);
    dl->AddText(ImVec2(pos.x + (size.x - tsz.x) * 0.5f, pos.y + (size.y - tsz.y) * 0.5f),
                text_col, text);
    if (font) ImGui::PopFont();
}

void draw_vec_icon(ImDrawList *dl, VecIcon icon, ImVec2 c, float s, ImU32 col) {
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
            float kw = hs * 0.56f;
            float g = 1.2f;
            dl->AddRect(ImVec2(c.x - kw * 0.5f, c.y - kw - g * 0.5f),
                        ImVec2(c.x + kw * 0.5f, c.y - g * 0.5f), col, 1.5f, 0, th);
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
        case VecIcon::Monitor:    return 0xE7F4;
        case VecIcon::Gamepad:    return 0xE7FC;
        case VecIcon::Collapse:   return 0xE76C;
        case VecIcon::Expand:     return 0xE76B;
        case VecIcon::Home:       return 0xE80F;
        case VecIcon::Back:       return 0xE72B;
        case VecIcon::Switcher:   return 0xE7C4;
        case VecIcon::VolUp:      return 0xE995;
        case VecIcon::VolDown:    return 0xE993;
        case VecIcon::Camera:     return 0xE722;
        case VecIcon::Power:      return 0xE7E8;
        case VecIcon::Fullscreen: return 0xE740;
        case VecIcon::Keymap:     return 0xE765;
        case VecIcon::Eye:        return 0xE7B3;
        case VecIcon::Edit:       return 0xE70F;
        case VecIcon::Settings:   return 0xE946;
        case VecIcon::Globe:      return 0xE774;
        case VecIcon::Sun:        return 0xE706;
        case VecIcon::Moon:       return 0xE708;
        case VecIcon::Palette:    return 0xE790;
    }
    return 0;
}

void draw_icon(ImDrawList *dl, ImFont *icon_font, VecIcon icon, ImVec2 c, float size, ImU32 col) {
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

} // namespace dex_ui

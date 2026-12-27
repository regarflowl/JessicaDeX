#include "keymap_overlay.h"
#include "keymapper_engine.h"
#include "qt_key_map.h"

#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <string>

namespace dex_km {

namespace {

static ImVec2 norm_to_screen(const NormPos &p, const SDL_FRect &r) {
    return ImVec2(r.x + p.x * r.w, r.y + p.y * r.h);
}

static void draw_centered_text(ImDrawList *dl, const ImVec2 &center, ImU32 col, const std::string &txt) {
    ImVec2 sz = ImGui::CalcTextSize(txt.c_str());
    dl->AddText(ImVec2(center.x - sz.x * 0.5f, center.y - sz.y * 0.5f), col, txt.c_str());
}

static void draw_dashed_arrow(ImDrawList *dl, const ImVec2 &a, const ImVec2 &b, ImU32 col) {
    float dx = b.x - a.x;
    float dy = b.y - a.y;
    float len = std::sqrt(dx * dx + dy * dy);
    if (len < 2.0f) return;
    float ux = dx / len;
    float uy = dy / len;
    const float dash = 8.0f;
    const float gap = 5.0f;
    for (float d = 0.0f; d < len; d += dash + gap) {
        float d2 = std::min(d + dash, len);
        dl->AddLine(ImVec2(a.x + ux * d, a.y + uy * d),
                    ImVec2(a.x + ux * d2, a.y + uy * d2), col, 2.0f);
    }
    // Arrowhead
    float ah = 9.0f;
    ImVec2 p1(b.x - ux * ah - uy * ah * 0.5f, b.y - uy * ah + ux * ah * 0.5f);
    ImVec2 p2(b.x - ux * ah + uy * ah * 0.5f, b.y - uy * ah - ux * ah * 0.5f);
    dl->AddTriangleFilled(b, p1, p2, col);
}

} // namespace

float steer_wheel_radius_px(const KeyMapNode &n, const SDL_FRect &video_rect) {
    float rx = 0.5f * (n.left_offset + n.right_offset) * video_rect.w;
    float ry = 0.5f * (n.up_offset + n.down_offset) * video_rect.h;
    return std::max(24.0f, 0.5f * (rx + ry));
}

void get_accent_rgb(int palette_idx, uint8_t &r, uint8_t &g, uint8_t &b,
                    uint8_t &hr, uint8_t &hg, uint8_t &hb) {
    static constexpr uint8_t kPal[5][6] = {
        {234,  88,  12, 249, 115,  22}, // 0: Amber
        { 37,  99, 235,  59, 130, 246}, // 1: Cobalt
        {  5, 150, 105,  16, 185, 129}, // 2: Emerald
        {220,  38,  38, 239,  68,  68}, // 3: Crimson
        {124,  58, 237, 139,  92, 246}, // 4: Violet
    };
    int idx = std::clamp(palette_idx, 0, 4);
    r  = kPal[idx][0]; g  = kPal[idx][1]; b  = kPal[idx][2];
    hr = kPal[idx][3]; hg = kPal[idx][4]; hb = kPal[idx][5];
}

void render_keymap_overlay(const KeyMapProfile &profile,
                           const SDL_FRect &video_rect,
                           float opacity,
                           bool mouse_locked,
                           int accent_palette,
                           bool user_paused,
                           int lang) {
    if (opacity <= 0.0f || video_rect.w <= 10.0f || video_rect.h <= 10.0f) {
        return;
    }

    ImDrawList *dl = ImGui::GetForegroundDrawList();
    dl->PushClipRect(ImVec2(video_rect.x, video_rect.y),
                     ImVec2(video_rect.x + video_rect.w, video_rect.y + video_rect.h), true);

    const auto &eng = KeymapperEngine::instance();
    float eff_opacity = user_paused ? (opacity * 0.35f) : opacity;
    uint8_t a_bg = static_cast<uint8_t>(std::clamp(eff_opacity * 210.0f, 0.0f, 255.0f));
    uint8_t a_fg = static_cast<uint8_t>(std::clamp(eff_opacity * 255.0f, 0.0f, 255.0f));
    uint8_t ar, ag, ab, ahr, ahg, ahb;
    get_accent_rgb(accent_palette, ar, ag, ab, ahr, ahg, ahb);

    ImU32 col_bg = IM_COL32(23, 25, 30, a_bg);
    ImU32 col_bg_active = IM_COL32(ar, ag, ab, std::min<int>(255, a_bg + 65));
    ImU32 col_border = IM_COL32(156, 163, 175, a_fg);
    ImU32 col_border_active = IM_COL32(ahr, ahg, ahb, 255);
    ImU32 col_text = IM_COL32(244, 245, 247, a_fg);

    // Free-look (smallEyes) badge only; center crosshair is controlled separately via render_crosshair()
    if (profile.mouse_move_map.enabled && profile.mouse_move_map.small_eyes.enabled) {
        ImVec2 ec = norm_to_screen(profile.mouse_move_map.small_eyes.pos, video_rect);
        dl->AddCircleFilled(ec, 14.0f, col_bg, 24);
        dl->AddCircle(ec, 14.0f, col_border, 24, 1.5f);
        draw_centered_text(dl, ec, col_text, binding_label(profile.mouse_move_map.small_eyes.key));
    }

    for (size_t i = 0; i < profile.nodes.size(); ++i) {
        const auto &n = profile.nodes[i];
        bool active = eng.is_node_active(i);

        if (n.type == NodeType::SteerWheel) {
            ImVec2 c = norm_to_screen(n.center_pos, video_rect);
            float r = steer_wheel_radius_px(n, video_rect);

            dl->AddCircleFilled(c, r, IM_COL32(18, 22, 30, a_bg / 2), 40);
            dl->AddCircle(c, r, active ? col_border_active : col_border, 40, 2.0f);

            draw_centered_text(dl, ImVec2(c.x, c.y - r + 14.0f), col_text, binding_label(n.up_key));
            draw_centered_text(dl, ImVec2(c.x, c.y + r - 14.0f), col_text, binding_label(n.down_key));
            draw_centered_text(dl, ImVec2(c.x - r + 14.0f, c.y), col_text, binding_label(n.left_key));
            draw_centered_text(dl, ImVec2(c.x + r - 14.0f, c.y), col_text, binding_label(n.right_key));

            float dx = 0.0f, dy = 0.0f;
            if (eng.get_steer_offset(i, dx, dy)) {
                ImVec2 dot(c.x + dx * video_rect.w, c.y + dy * video_rect.h);
                dl->AddCircleFilled(dot, 10.0f, col_bg_active, 20);
                dl->AddCircle(dot, 10.0f, col_border_active, 20, 1.5f);
            } else {
                dl->AddCircleFilled(c, 5.0f, col_border, 12);
            }
        } else if (n.type == NodeType::Drag) {
            ImVec2 a = norm_to_screen(n.start_pos, video_rect);
            ImVec2 b = norm_to_screen(n.end_pos, video_rect);
            draw_dashed_arrow(dl, a, b, active ? col_border_active : col_border);
            dl->AddCircleFilled(a, 15.0f, active ? col_bg_active : col_bg, 24);
            dl->AddCircle(a, 15.0f, active ? col_border_active : col_border, 24, 1.5f);
            draw_centered_text(dl, a, col_text, binding_label(n.key));
        } else if (n.type == NodeType::ClickMulti) {
            for (size_t j = 0; j < n.click_nodes.size(); ++j) {
                ImVec2 p = norm_to_screen(n.click_nodes[j].pos, video_rect);
                if (j + 1 < n.click_nodes.size()) {
                    ImVec2 q = norm_to_screen(n.click_nodes[j + 1].pos, video_rect);
                    dl->AddLine(p, q, active ? col_border_active : col_border, 1.5f);
                }
                dl->AddCircleFilled(p, 14.0f, active ? col_bg_active : col_bg, 24);
                dl->AddCircle(p, 14.0f, active ? col_border_active : col_border, 24, 1.5f);
                std::string lbl = (j == 0) ? binding_label(n.key) : ("#" + std::to_string(j + 1));
                draw_centered_text(dl, p, col_text, lbl);
            }
        } else if (n.type == NodeType::MobaSkill) {
            ImVec2 c = norm_to_screen(n.pos, video_rect);
            float r = std::max(16.0f, n.skill_range * video_rect.w * 0.45f);
            dl->AddCircle(c, r, active ? col_border_active : col_border, 24, 1.2f);
            std::string lbl = binding_label(n.key);
            ImVec2 tsz = ImGui::CalcTextSize(lbl.c_str());
            float pw = std::max(26.0f, tsz.x + 12.0f);
            float ph = std::max(22.0f, tsz.y + 8.0f);
            ImVec2 p0(c.x - pw * 0.5f, c.y - ph * 0.5f);
            ImVec2 p1(c.x + pw * 0.5f, c.y + ph * 0.5f);
            dl->AddRectFilled(p0, p1, active ? col_bg_active : col_bg, 5.0f);
            dl->AddRect(p0, p1, active ? col_border_active : col_border, 5.0f, 0, active ? 1.8f : 1.2f);
            draw_centered_text(dl, c, col_text, lbl);
        } else {
            // MSI App Player / BlueStacks style rounded keycap pill
            ImVec2 c = norm_to_screen(n.pos, video_rect);
            std::string lbl = binding_label(n.key);
            if (n.type == NodeType::ClickTwice) {
                lbl += " 2x";
            }
            ImVec2 tsz = ImGui::CalcTextSize(lbl.c_str());
            float pw = std::max(26.0f, tsz.x + 12.0f);
            float ph = std::max(22.0f, tsz.y + 8.0f);
            ImVec2 p0(c.x - pw * 0.5f, c.y - ph * 0.5f);
            ImVec2 p1(c.x + pw * 0.5f, c.y + ph * 0.5f);
            dl->AddRectFilled(p0, p1, active ? col_bg_active : col_bg, 5.0f);
            dl->AddRect(p0, p1, active ? col_border_active : col_border, 5.0f, 0, active ? 1.8f : 1.2f);
            draw_centered_text(dl, c, col_text, lbl);
        }
    }

    // Top-center status pill (Paused for chat or FPS Aim Lock ON)
    if (user_paused) {
        std::string sw_lbl = binding_label(profile.switch_key);
        std::string pill = (lang == 1)
            ? ("Keymapper DIJEDA (Chat) - Tekan F1 atau Ctrl+" + sw_lbl + " untuk lanjut")
            : ("Keymapper PAUSED (Chat) - Press F1 or Ctrl+" + sw_lbl + " to resume");
        ImVec2 sz = ImGui::CalcTextSize(pill.c_str());
        float cx = video_rect.x + video_rect.w * 0.5f;
        ImVec2 pmin(cx - sz.x * 0.5f - 12.0f, video_rect.y + 10.0f);
        ImVec2 pmax(cx + sz.x * 0.5f + 12.0f, video_rect.y + 10.0f + sz.y + 8.0f);
        dl->AddRectFilled(pmin, pmax, IM_COL32(23, 25, 30, 236), 12.0f);
        dl->AddRect(pmin, pmax, IM_COL32(251, 191, 36, 235), 12.0f, 0, 1.3f);
        dl->AddText(ImVec2(pmin.x + 12.0f, pmin.y + 4.0f), IM_COL32(251, 191, 36, 255), pill.c_str());
    } else if (mouse_locked && profile.mouse_move_map.enabled) {
        std::string sw_lbl = binding_label(profile.switch_key);
        std::string pill = (lang == 1)
            ? ("Aim Lock AKTIF - Tekan " + sw_lbl + " atau Esc untuk lepas")
            : ("Aim Lock ON - Press " + sw_lbl + " or Esc to release");
        ImVec2 sz = ImGui::CalcTextSize(pill.c_str());
        float cx = video_rect.x + video_rect.w * 0.5f;
        ImVec2 pmin(cx - sz.x * 0.5f - 12.0f, video_rect.y + 10.0f);
        ImVec2 pmax(cx + sz.x * 0.5f + 12.0f, video_rect.y + 10.0f + sz.y + 8.0f);
        dl->AddRectFilled(pmin, pmax, IM_COL32(23, 25, 30, 232), 12.0f);
        dl->AddRect(pmin, pmax, IM_COL32(ahr, ahg, ahb, 235), 12.0f, 0, 1.3f);
        dl->AddText(ImVec2(pmin.x + 12.0f, pmin.y + 4.0f), IM_COL32(ahr, ahg, ahb, 255), pill.c_str());
    }

    dl->PopClipRect();
}

void render_crosshair(const SDL_FRect &video_rect, const UiConfig &cfg) {
    if (!cfg.show_crosshair || video_rect.w <= 10.0f || video_rect.h <= 10.0f) {
        return;
    }

    static const ImU32 kColors[] = {
        IM_COL32(34, 255, 102, 240),  // 0: Green
        IM_COL32(34, 211, 238, 240),  // 1: Cyan
        IM_COL32(251, 191, 36, 240),  // 2: Amber
        IM_COL32(248, 64, 64, 240),   // 3: Red
        IM_COL32(248, 250, 252, 240), // 4: White
    };
    int cidx = std::clamp(cfg.crosshair_color, 0, 4);
    ImU32 col = kColors[cidx];
    ImU32 outline = IM_COL32(0, 0, 0, 170);

    float cx = video_rect.x + video_rect.w * 0.5f;
    float cy = video_rect.y + video_rect.h * 0.5f;
    float sz = std::clamp(cfg.crosshair_size, 6.0f, 28.0f);
    float gap = std::max(2.5f, sz * 0.28f);

    ImDrawList *dl = ImGui::GetForegroundDrawList();
    dl->PushClipRect(ImVec2(video_rect.x, video_rect.y),
                     ImVec2(video_rect.x + video_rect.w, video_rect.y + video_rect.h), true);

    auto line_outlined = [&](ImVec2 a, ImVec2 b, float thick) {
        dl->AddLine(a, b, outline, thick + 2.0f);
        dl->AddLine(a, b, col, thick);
    };

    switch (cfg.crosshair_style) {
        case 1: { // Dot
            float r = std::max(2.0f, sz * 0.22f);
            dl->AddCircleFilled(ImVec2(cx, cy), r + 1.2f, outline, 16);
            dl->AddCircleFilled(ImVec2(cx, cy), r, col, 16);
            break;
        }
        case 2: { // Circle + Dot
            dl->AddCircle(ImVec2(cx, cy), sz * 0.85f, outline, 32, 3.2f);
            dl->AddCircle(ImVec2(cx, cy), sz * 0.85f, col, 32, 1.5f);
            dl->AddCircleFilled(ImVec2(cx, cy), 2.5f, outline, 12);
            dl->AddCircleFilled(ImVec2(cx, cy), 1.7f, col, 12);
            break;
        }
        case 3: { // Tactical (Cross + Circle)
            float r = sz * 0.72f;
            dl->AddCircle(ImVec2(cx, cy), r, outline, 32, 3.0f);
            dl->AddCircle(ImVec2(cx, cy), r, col, 32, 1.3f);
            line_outlined(ImVec2(cx - sz * 1.25f, cy), ImVec2(cx - gap, cy), 1.6f);
            line_outlined(ImVec2(cx + gap, cy), ImVec2(cx + sz * 1.25f, cy), 1.6f);
            line_outlined(ImVec2(cx, cy - sz * 1.25f), ImVec2(cx, cy - gap), 1.6f);
            line_outlined(ImVec2(cx, cy + gap), ImVec2(cx, cy + sz * 1.25f), 1.6f);
            break;
        }
        case 4: { // Chevron
            ImVec2 tip(cx, cy);
            ImVec2 left(cx - sz * 0.85f, cy + sz * 0.85f);
            ImVec2 right(cx + sz * 0.85f, cy + sz * 0.85f);
            line_outlined(left, tip, 2.0f);
            line_outlined(tip, right, 2.0f);
            break;
        }
        case 0:
        default: { // Plus (classic with center gap)
            line_outlined(ImVec2(cx - sz, cy), ImVec2(cx - gap, cy), 1.8f);
            line_outlined(ImVec2(cx + gap, cy), ImVec2(cx + sz, cy), 1.8f);
            line_outlined(ImVec2(cx, cy - sz), ImVec2(cx, cy - gap), 1.8f);
            line_outlined(ImVec2(cx, cy + gap), ImVec2(cx, cy + sz), 1.8f);
            break;
        }
    }

    dl->PopClipRect();
}

} // namespace dex_km

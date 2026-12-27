#include "keymap_editor.h"
#include "keymap_loader.h"
#include "keymap_overlay.h"
#include "keymapper_engine.h"
#include "qt_key_map.h"

#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>

namespace fs = std::filesystem;

namespace dex_km {

namespace {

static ImVec2 norm_to_px(const NormPos &p, const SDL_FRect &r) {
    return ImVec2(r.x + p.x * r.w, r.y + p.y * r.h);
}

static NormPos px_to_norm_clamped(const ImVec2 &pt, const SDL_FRect &r) {
    NormPos p;
    p.x = std::clamp((pt.x - r.x) / std::max(1.0f, r.w), 0.01f, 0.99f);
    p.y = std::clamp((pt.y - r.y) / std::max(1.0f, r.h), 0.01f, 0.99f);
    return p;
}

static float dist2(const ImVec2 &a, const ImVec2 &b) {
    float dx = a.x - b.x;
    float dy = a.y - b.y;
    return dx * dx + dy * dy;
}

static bool validate_profile_name(const std::string &raw, std::string &clean_out, bool is_id, std::string &err_out) {
    size_t start = 0;
    while (start < raw.size() && (raw[start] == ' ' || raw[start] == '\t')) ++start;
    size_t end = raw.size();
    while (end > start && (raw[end - 1] == ' ' || raw[end - 1] == '\t')) --end;
    std::string nm = raw.substr(start, end - start);
    if (nm.empty()) {
        nm = "custom_profile";
    }
    if (nm.size() > 64) {
        err_out = is_id ? "Nama profil maksimal 64 karakter" : "Profile name max 64 characters";
        return false;
    }
    if (nm == "." || nm == ".." || nm.find("..") != std::string::npos || nm.back() == '.') {
        err_out = is_id ? "Nama tidak boleh mengandung '..' atau diakhiri titik" : "Name cannot contain '..' or end with '.'";
        return false;
    }
    for (unsigned char c : nm) {
        if (c < 0x20 || c == '\\' || c == '/' || c == ':' || c == '*' ||
            c == '?' || c == '"' || c == '<' || c == '>' || c == '|') {
            err_out = is_id ? "Karakter ilegal: \\ / : * ? \" < > |" : "Illegal character: \\ / : * ? \" < > |";
            return false;
        }
    }
    std::string upper;
    upper.reserve(nm.size());
    for (unsigned char c : nm) {
        upper.push_back((c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : static_cast<char>(c));
    }
    static const char *kReserved[] = {
        "CON", "PRN", "AUX", "NUL",
        "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
        "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9",
    };
    for (const char *r : kReserved) {
        if (upper == r) {
            err_out = is_id ? "Nama perangkat Windows tidak diizinkan" : "Reserved Windows device name";
            return false;
        }
    }
    clean_out = nm;
    return true;
}

} // namespace

void KeymapEditor::open(const KeyMapProfile &profile) {
    open_ = true;
    draft_ = profile;
    if (draft_.name.empty()) {
        draft_.name = "custom_profile";
    }
    if (!draft_.switch_key.is_valid()) {
        draft_.switch_key = parse_qt_key("Key_QuoteLeft");
    }
    std::snprintf(name_buf_, sizeof(name_buf_), "%s", draft_.name.c_str());
    std::snprintf(pkg_buf_, sizeof(pkg_buf_), "%s", draft_.package_name.c_str());
    selected_node_ = -1;
    selected_sub_idx_ = -1;
    drag_target_ = DragTarget::None;
    rebind_target_ = RebindTarget::None;
    confirm_delete_ = false;
    recording_macro_ = false;
    macro_last_ms_ = 0;
    macro_steps_.clear();
    status_msg_.clear();

    KeymapperEngine::instance().set_paused(true);
}

void KeymapEditor::close() {
    open_ = false;
    drag_target_ = DragTarget::None;
    rebind_target_ = RebindTarget::None;
    recording_macro_ = false;
    macro_steps_.clear();
    KeymapperEngine::instance().set_paused(false);
}

void KeymapEditor::apply_rebind(const KeyBinding &b) {
    if (!b.is_valid()) return;
    if (rebind_target_ == RebindTarget::SwitchKey) {
        draft_.switch_key = b;
    } else if (rebind_target_ == RebindTarget::SmallEyesKey) {
        draft_.mouse_move_map.small_eyes.key = b;
    } else if (selected_node_ >= 0 && selected_node_ < static_cast<int>(draft_.nodes.size())) {
        auto &n = draft_.nodes[selected_node_];
        switch (rebind_target_) {
            case RebindTarget::NodeKey:    n.key = b; break;
            case RebindTarget::SteerUp:    n.up_key = b; break;
            case RebindTarget::SteerDown:  n.down_key = b; break;
            case RebindTarget::SteerLeft:  n.left_key = b; break;
            case RebindTarget::SteerRight: n.right_key = b; break;
            default: break;
        }
    }
    rebind_target_ = RebindTarget::None;
}

bool KeymapEditor::process_event(const SDL_Event &event) {
    if (!open_) return false;

    if (rebind_target_ != RebindTarget::None) {
        if (event.type == SDL_EVENT_KEY_DOWN) {
            if (event.key.key == SDLK_ESCAPE) {
                rebind_target_ = RebindTarget::None;
                return true;
            }
            std::string qt = sdl_key_to_qt(event.key.key);
            if (!qt.empty()) {
                apply_rebind(parse_qt_key(qt));
            }
            return true;
        }
        if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
            std::string qt = sdl_mouse_to_qt(event.button.button);
            if (!qt.empty()) {
                apply_rebind(parse_qt_key(qt));
            }
            return true;
        }
    }

    if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_DELETE && !ImGui::GetIO().WantTextInput) {
        if (selected_node_ >= 0 && selected_node_ < static_cast<int>(draft_.nodes.size())) {
            draft_.nodes.erase(draft_.nodes.begin() + selected_node_);
            selected_node_ = -1;
            return true;
        } else if (selected_node_ == -2) {
            draft_.mouse_move_map.enabled = false;
            selected_node_ = -1;
            return true;
        } else if (selected_node_ == -3) {
            draft_.mouse_move_map.small_eyes.enabled = false;
            selected_node_ = -1;
            return true;
        }
    }

    // Consume all input while in Edit Mode so nothing leaks to Android
    return event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP ||
           event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP ||
           event.type == SDL_EVENT_MOUSE_MOTION || event.type == SDL_EVENT_MOUSE_WHEEL;
}

void KeymapEditor::render(const SDL_FRect &video_rect,
                          float sidebar_width,
                          UiConfig &ui_cfg,
                          const std::function<void(const KeyMapProfile &)> &on_saved,
                          const std::function<void(const std::string &)> &on_deleted) {
    if (!open_) return;

    ImGuiIO &io = ImGui::GetIO();
    const float palette_w = 248.0f;

    // 1. Dimmed interactive canvas over video_rect
    ImGui::SetNextWindowPos(ImVec2(video_rect.x, video_rect.y));
    ImGui::SetNextWindowSize(ImVec2(video_rect.w, video_rect.h));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.0f, 0.0f, 0.0f, 0.28f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);

    ImGuiWindowFlags canvas_flags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;

    if (ImGui::Begin("##KeymapEditorCanvas", nullptr, canvas_flags)) {
        ImDrawList *dl = ImGui::GetWindowDrawList();
        ImVec2 mouse = io.MousePos;
        bool canvas_hovered = ImGui::IsWindowHovered();
        uint8_t ar, ag, ab, ahr, ahg, ahb;
        get_accent_rgb(ui_cfg.accent_palette, ar, ag, ab, ahr, ahg, ahb);

        // Macro recorder click capture OR node hit-test on mouse down
        if (canvas_hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && rebind_target_ == RebindTarget::None) {
            if (recording_macro_) {
                uint64_t now = SDL_GetTicks();
                int delay = macro_steps_.empty() ? 0 : static_cast<int>(std::clamp<uint64_t>(now - macro_last_ms_, 25, 3000));
                macro_last_ms_ = now;
                macro_steps_.push_back({delay, px_to_norm_clamped(mouse, video_rect)});
            } else {
                selected_node_ = -1;
                selected_sub_idx_ = -1;
                drag_target_ = DragTarget::None;

            if (draft_.mouse_move_map.enabled && draft_.mouse_move_map.small_eyes.enabled) {
                ImVec2 c = norm_to_px(draft_.mouse_move_map.small_eyes.pos, video_rect);
                if (dist2(mouse, c) <= 20.0f * 20.0f) {
                    selected_node_ = -3;
                    drag_target_ = DragTarget::SmallEyesPos;
                }
            }

            if (selected_node_ == -1 && draft_.mouse_move_map.enabled) {
                ImVec2 c = norm_to_px(draft_.mouse_move_map.start_pos, video_rect);
                if (dist2(mouse, c) <= 24.0f * 24.0f) {
                    selected_node_ = -2;
                    drag_target_ = DragTarget::MouseLookPos;
                }
            }

            if (selected_node_ == -1) {
                for (int i = static_cast<int>(draft_.nodes.size()) - 1; i >= 0; --i) {
                    const auto &n = draft_.nodes[i];
                    if (n.type == NodeType::SteerWheel) {
                        ImVec2 c = norm_to_px(n.center_pos, video_rect);
                        float r = steer_wheel_radius_px(n, video_rect);
                        ImVec2 handle(c.x + r, c.y);
                        if (dist2(mouse, handle) <= 14.0f * 14.0f) {
                            selected_node_ = i;
                            drag_target_ = DragTarget::SteerRadius;
                            break;
                        }
                        if (dist2(mouse, c) <= r * r) {
                            selected_node_ = i;
                            drag_target_ = DragTarget::NodePos;
                            break;
                        }
                    } else if (n.type == NodeType::Drag) {
                        ImVec2 a = norm_to_px(n.start_pos, video_rect);
                        ImVec2 b = norm_to_px(n.end_pos, video_rect);
                        if (dist2(mouse, b) <= 18.0f * 18.0f) {
                            selected_node_ = i;
                            drag_target_ = DragTarget::DragEnd;
                            break;
                        }
                        if (dist2(mouse, a) <= 20.0f * 20.0f) {
                            selected_node_ = i;
                            drag_target_ = DragTarget::NodePos;
                            break;
                        }
                    } else if (n.type == NodeType::ClickMulti) {
                        for (int j = static_cast<int>(n.click_nodes.size()) - 1; j >= 0; --j) {
                            ImVec2 c = norm_to_px(n.click_nodes[j].pos, video_rect);
                            if (dist2(mouse, c) <= 20.0f * 20.0f) {
                                selected_node_ = i;
                                selected_sub_idx_ = j;
                                drag_target_ = DragTarget::ClickMultiSub;
                                break;
                            }
                        }
                        if (selected_node_ != -1) break;
                    } else {
                        ImVec2 c = norm_to_px(n.pos, video_rect);
                        if (dist2(mouse, c) <= 22.0f * 22.0f) {
                            selected_node_ = i;
                            drag_target_ = DragTarget::NodePos;
                            break;
                        }
                    }
                }
            }
            }
        }

        // Dragging active node
        if (drag_target_ != DragTarget::None) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                NormPos np = px_to_norm_clamped(mouse, video_rect);
                if (drag_target_ == DragTarget::MouseLookPos) {
                    draft_.mouse_move_map.start_pos = np;
                } else if (drag_target_ == DragTarget::SmallEyesPos) {
                    draft_.mouse_move_map.small_eyes.pos = np;
                } else if (selected_node_ >= 0 && selected_node_ < static_cast<int>(draft_.nodes.size())) {
                    auto &n = draft_.nodes[selected_node_];
                    if (n.type == NodeType::SteerWheel) {
                        if (drag_target_ == DragTarget::SteerRadius) {
                            ImVec2 c = norm_to_px(n.center_pos, video_rect);
                            float dist_px = std::sqrt(dist2(mouse, c));
                            float rad = std::clamp(dist_px / std::max(1.0f, video_rect.w), 0.03f, 0.28f);
                            float aspect = std::clamp(video_rect.w / std::max(1.0f, video_rect.h), 0.4f, 3.0f);
                            n.left_offset = n.right_offset = rad;
                            n.up_offset = n.down_offset = std::clamp(rad * aspect, 0.03f, 0.45f);
                        } else {
                            n.center_pos = np;
                        }
                    } else if (n.type == NodeType::Drag) {
                        if (drag_target_ == DragTarget::DragEnd) n.end_pos = np;
                        else n.start_pos = np;
                    } else if (n.type == NodeType::ClickMulti) {
                        if (selected_sub_idx_ >= 0 && selected_sub_idx_ < static_cast<int>(n.click_nodes.size())) {
                            n.click_nodes[selected_sub_idx_].pos = np;
                        }
                    } else {
                        n.pos = np;
                    }
                }
            } else {
                drag_target_ = DragTarget::None;
            }
        }

        // Draw FPS Aim Lock node
        if (draft_.mouse_move_map.enabled) {
            ImVec2 c = norm_to_px(draft_.mouse_move_map.start_pos, video_rect);
            bool sel = (selected_node_ == -2);
            ImU32 col = sel ? IM_COL32(ahr, ahg, ahb, 255) : IM_COL32(229, 231, 235, 230);
            dl->AddCircleFilled(c, 18.0f, sel ? IM_COL32(ar, ag, ab, 215) : IM_COL32(23, 25, 30, 200), 24);
            dl->AddCircle(c, 18.0f, col, 24, sel ? 2.5f : 1.5f);
            dl->AddLine(ImVec2(c.x - 10, c.y), ImVec2(c.x + 10, c.y), col, 1.5f);
            dl->AddLine(ImVec2(c.x, c.y - 10), ImVec2(c.x, c.y + 10), col, 1.5f);
            std::string tag = "Aim (" + binding_label(draft_.switch_key) + ")";
            ImVec2 tsz = ImGui::CalcTextSize(tag.c_str());
            dl->AddText(ImVec2(c.x - tsz.x * 0.5f, c.y + 22.0f), col, tag.c_str());

            if (draft_.mouse_move_map.small_eyes.enabled) {
                ImVec2 ec = norm_to_px(draft_.mouse_move_map.small_eyes.pos, video_rect);
                bool esel = (selected_node_ == -3);
                ImU32 ecol = esel ? IM_COL32(ahr, ahg, ahb, 255) : IM_COL32(147, 197, 253, 235);
                dl->AddCircleFilled(ec, 15.0f, esel ? IM_COL32(ar, ag, ab, 215) : IM_COL32(23, 25, 30, 205), 24);
                dl->AddCircle(ec, 15.0f, ecol, 24, esel ? 2.5f : 1.5f);
                std::string elbl = "Eye";
                ImVec2 esz = ImGui::CalcTextSize(elbl.c_str());
                dl->AddText(ImVec2(ec.x - esz.x * 0.5f, ec.y - esz.y * 0.5f), ecol, elbl.c_str());
                std::string etag = binding_label(draft_.mouse_move_map.small_eyes.key);
                ImVec2 etsz = ImGui::CalcTextSize(etag.c_str());
                dl->AddText(ImVec2(ec.x - etsz.x * 0.5f, ec.y + 18.0f), ecol, etag.c_str());
            }
        }

        // Draw all keyMapNodes
        for (int i = 0; i < static_cast<int>(draft_.nodes.size()); ++i) {
            const auto &n = draft_.nodes[i];
            bool sel = (selected_node_ == i);
            ImU32 bg = sel ? IM_COL32(ar, ag, ab, 225) : IM_COL32(23, 25, 30, 215);
            ImU32 bd = sel ? IM_COL32(ahr, ahg, ahb, 255) : IM_COL32(156, 163, 175, 220);
            ImU32 tx = IM_COL32(244, 245, 247, 255);

            if (n.type == NodeType::SteerWheel) {
                ImVec2 c = norm_to_px(n.center_pos, video_rect);
                float r = steer_wheel_radius_px(n, video_rect);
                dl->AddCircleFilled(c, r, sel ? IM_COL32(ar, ag, ab, 80) : IM_COL32(23, 25, 30, 120), 40);
                dl->AddCircle(c, r, bd, 40, sel ? 2.5f : 1.8f);
                // Interactive resize handle on right edge of WASD wheel
                ImVec2 rh(c.x + r, c.y);
                dl->AddCircleFilled(rh, 6.5f, sel ? IM_COL32(ahr, ahg, ahb, 255) : IM_COL32(180, 186, 198, 220), 16);
                dl->AddCircle(rh, 6.5f, IM_COL32(17, 18, 21, 220), 16, 1.5f);
                auto draw_lbl = [&](ImVec2 p, const std::string &s) {
                    ImVec2 sz = ImGui::CalcTextSize(s.c_str());
                    dl->AddText(ImVec2(p.x - sz.x * 0.5f, p.y - sz.y * 0.5f), tx, s.c_str());
                };
                draw_lbl(ImVec2(c.x, c.y - r + 14), binding_label(n.up_key));
                draw_lbl(ImVec2(c.x, c.y + r - 14), binding_label(n.down_key));
                draw_lbl(ImVec2(c.x - r + 14, c.y), binding_label(n.left_key));
                draw_lbl(ImVec2(c.x + r - 14, c.y), binding_label(n.right_key));
            } else if (n.type == NodeType::Drag) {
                ImVec2 a = norm_to_px(n.start_pos, video_rect);
                ImVec2 b = norm_to_px(n.end_pos, video_rect);
                dl->AddLine(a, b, bd, 2.0f);
                dl->AddCircleFilled(a, 16.0f, bg, 24);
                dl->AddCircle(a, 16.0f, bd, 24, sel ? 2.5f : 1.5f);
                dl->AddCircleFilled(b, 10.0f, sel ? IM_COL32(ahr, ahg, ahb, 225) : IM_COL32(55, 65, 81, 215), 16);
                dl->AddCircle(b, 10.0f, bd, 16, 1.5f);
                std::string lbl = binding_label(n.key);
                ImVec2 sz = ImGui::CalcTextSize(lbl.c_str());
                dl->AddText(ImVec2(a.x - sz.x * 0.5f, a.y - sz.y * 0.5f), tx, lbl.c_str());
            } else if (n.type == NodeType::ClickMulti) {
                for (size_t j = 0; j < n.click_nodes.size(); ++j) {
                    ImVec2 p = norm_to_px(n.click_nodes[j].pos, video_rect);
                    if (j + 1 < n.click_nodes.size()) {
                        ImVec2 q = norm_to_px(n.click_nodes[j + 1].pos, video_rect);
                        dl->AddLine(p, q, bd, 1.5f);
                    }
                }
                for (size_t j = 0; j < n.click_nodes.size(); ++j) {
                    ImVec2 p = norm_to_px(n.click_nodes[j].pos, video_rect);
                    bool ssel = sel && (selected_sub_idx_ == static_cast<int>(j));
                    dl->AddCircleFilled(p, 15.0f, ssel ? IM_COL32(ahr, ahg, ahb, 235) : bg, 24);
                    dl->AddCircle(p, 15.0f, bd, 24, ssel ? 2.5f : 1.5f);
                    std::string lbl = (j == 0)
                                          ? (binding_label(n.key) + "#1")
                                          : ("#" + std::to_string(j + 1));
                    ImVec2 sz = ImGui::CalcTextSize(lbl.c_str());
                    dl->AddText(ImVec2(p.x - sz.x * 0.5f, p.y - sz.y * 0.5f), tx, lbl.c_str());
                }
            } else {
                ImVec2 c = norm_to_px(n.pos, video_rect);
                if (n.type == NodeType::MobaSkill) {
                    float mr = std::max(20.0f, n.skill_range * video_rect.w * 0.45f);
                    dl->AddCircle(c, mr, bd, 24, sel ? 2.0f : 1.2f);
                }
                std::string lbl = binding_label(n.key);
                if (n.type == NodeType::ClickTwice) {
                    lbl += " 2x";
                } else if (n.type == NodeType::MobaSkill) {
                    lbl += " *";
                }
                float rad = std::max(16.0f, ImGui::CalcTextSize(lbl.c_str()).x * 0.5f + 7.0f);
                dl->AddCircleFilled(c, rad, bg, 24);
                dl->AddCircle(c, rad, bd, 24, sel ? 2.5f : 1.5f);
                ImVec2 sz = ImGui::CalcTextSize(lbl.c_str());
                dl->AddText(ImVec2(c.x - sz.x * 0.5f, c.y - sz.y * 0.5f), tx, lbl.c_str());
            }
        }

        // Live Macro Recorder preview path
        if (recording_macro_ && !macro_steps_.empty()) {
            ImVec2 prev;
            for (size_t k = 0; k < macro_steps_.size(); ++k) {
                ImVec2 pt = norm_to_px(macro_steps_[k].pos, video_rect);
                if (k > 0) {
                    dl->AddLine(prev, pt, IM_COL32(239, 68, 68, 220), 2.0f);
                }
                dl->AddCircleFilled(pt, 14.0f, IM_COL32(220, 38, 38, 210), 20);
                dl->AddCircle(pt, 14.0f, IM_COL32(254, 202, 202, 255), 20, 1.5f);
                std::string step_lbl = std::to_string(k + 1);
                ImVec2 ssz = ImGui::CalcTextSize(step_lbl.c_str());
                dl->AddText(ImVec2(pt.x - ssz.x * 0.5f, pt.y - ssz.y * 0.5f), IM_COL32(255, 255, 255, 255), step_lbl.c_str());
                prev = pt;
            }
        }

        // Top banner
        const char *banner = recording_macro_
            ? "REC Macro: Click points on screen, then Stop Macro"
            : "Keymap Editor";
        ImVec2 bsz = ImGui::CalcTextSize(banner);
        float cx = video_rect.x + video_rect.w * 0.5f;
        dl->AddRectFilled(ImVec2(cx - bsz.x * 0.5f - 12, video_rect.y + 8),
                          ImVec2(cx + bsz.x * 0.5f + 12, video_rect.y + 8 + bsz.y + 8),
                          IM_COL32(23, 25, 30, 235), 8.0f);
        dl->AddRect(ImVec2(cx - bsz.x * 0.5f - 12, video_rect.y + 8),
                    ImVec2(cx + bsz.x * 0.5f + 12, video_rect.y + 8 + bsz.y + 8),
                    IM_COL32(ahr, ahg, ahb, 200), 8.0f, 0, 1.0f);
        dl->AddText(ImVec2(cx - bsz.x * 0.5f, video_rect.y + 12), IM_COL32(ahr, ahg, ahb, 255), banner);
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();

    // Live crosshair preview while editing
    if (ui_cfg.show_crosshair) {
        render_crosshair(video_rect, ui_cfg);
    }

    // 2. Right-side Editor Palette
    float px = io.DisplaySize.x - sidebar_width - palette_w - 8.0f;
    float py = 12.0f;
    float ph = std::min(io.DisplaySize.y - 24.0f, 600.0f);
    ImGui::SetNextWindowPos(ImVec2(std::max(8.0f, px), py), ImGuiCond_Appearing);
    ImGui::SetNextWindowSize(ImVec2(palette_w, ph), ImGuiCond_Always);

    auto tr = [&](const char *en, const char *id) {
        return ui_cfg.language == 1 ? id : en;
    };

    ImGuiWindowFlags pal_flags = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse;
    bool keep_open = true;
    if (ImGui::Begin("Keymap Editor", &keep_open, pal_flags)) {
        ImGui::TextDisabled("%s", tr("Add Controls", "Tambah Kontrol"));
        if (ImGui::Button(tr("+ Tap (Click)", "+ Ketuk (Tap)"), ImVec2(-1, 28))) {
            KeyMapNode n;
            n.type = NodeType::Click;
            n.key = parse_qt_key("Key_F");
            n.pos = {0.5f, 0.5f};
            draft_.nodes.push_back(n);
            selected_node_ = static_cast<int>(draft_.nodes.size()) - 1;
        }
        if (ImGui::Button(tr("+ Hold-Toggle (2x Tap)", "+ Tahan-Toggle (2x Tap)"), ImVec2(-1, 28))) {
            KeyMapNode n;
            n.type = NodeType::ClickTwice;
            n.key = parse_qt_key("Key_E");
            n.pos = {0.5f, 0.5f};
            draft_.nodes.push_back(n);
            selected_node_ = static_cast<int>(draft_.nodes.size()) - 1;
        }
        if (ImGui::Button(tr("+ WASD Joystick", "+ Joystick WASD"), ImVec2(-1, 28))) {
            KeyMapNode n;
            n.type = NodeType::SteerWheel;
            n.center_pos = {0.18f, 0.75f};
            n.up_key = parse_qt_key("Key_W");
            n.down_key = parse_qt_key("Key_S");
            n.left_key = parse_qt_key("Key_A");
            n.right_key = parse_qt_key("Key_D");
            n.left_offset = n.right_offset = 0.10f;
            n.up_offset = n.down_offset = 0.14f;
            draft_.nodes.push_back(n);
            selected_node_ = static_cast<int>(draft_.nodes.size()) - 1;
        }
        if (ImGui::Button("+ FPS Aim Lock", ImVec2(-1, 28))) {
            draft_.mouse_move_map.enabled = true;
            draft_.mouse_move_map.start_pos = {0.57f, 0.5f};
            selected_node_ = -2;
        }
        if (ImGui::Button(tr("+ Swipe / Drag", "+ Geser / Drag"), ImVec2(-1, 28))) {
            KeyMapNode n;
            n.type = NodeType::Drag;
            n.key = parse_qt_key("Key_V");
            n.start_pos = {0.42f, 0.5f};
            n.end_pos = {0.58f, 0.5f};
            n.drag_speed = 1.0f;
            draft_.nodes.push_back(n);
            selected_node_ = static_cast<int>(draft_.nodes.size()) - 1;
        }
        if (ImGui::Button(tr("+ Multi-Tap Macro", "+ Makro Multi-Tap"), ImVec2(-1, 28))) {
            KeyMapNode n;
            n.type = NodeType::ClickMulti;
            n.key = parse_qt_key("Key_G");
            n.click_nodes.push_back({0, {0.45f, 0.50f}});
            n.click_nodes.push_back({80, {0.55f, 0.50f}});
            draft_.nodes.push_back(n);
            selected_node_ = static_cast<int>(draft_.nodes.size()) - 1;
            selected_sub_idx_ = 0;
        }
        if (recording_macro_) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.78f, 0.16f, 0.16f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.88f, 0.22f, 0.22f, 1.0f));
            if (ImGui::Button(tr("Stop Macro Recording", "Hentikan Rekam Makro"), ImVec2(-1, 28))) {
                recording_macro_ = false;
                if (!macro_steps_.empty()) {
                    KeyMapNode n;
                    n.type = NodeType::ClickMulti;
                    n.key = parse_qt_key("Key_G");
                    n.click_nodes = macro_steps_;
                    draft_.nodes.push_back(n);
                    selected_node_ = static_cast<int>(draft_.nodes.size()) - 1;
                    selected_sub_idx_ = 0;
                    status_msg_ = std::string(tr("Recorded ", "Terekam ")) +
                                  std::to_string(macro_steps_.size()) +
                                  tr(" macro taps", " titik makro");
                }
                macro_steps_.clear();
            }
            ImGui::PopStyleColor(2);
        } else {
            if (ImGui::Button(tr("Record Macro (Click)", "Rekam Makro (Klik)"), ImVec2(-1, 28))) {
                recording_macro_ = true;
                macro_last_ms_ = SDL_GetTicks();
                macro_steps_.clear();
                selected_node_ = -1;
                status_msg_ = tr("Click points on canvas to record macro", "Klik titik di layar untuk rekam makro");
            }
        }
        if (ImGui::Button(tr("+ MOBA Skill Aim", "+ Skill Aim MOBA"), ImVec2(-1, 28))) {
            KeyMapNode n;
            n.type = NodeType::MobaSkill;
            n.key = parse_qt_key("Key_Q");
            n.pos = {0.78f, 0.78f};
            n.skill_range = 0.14f;
            draft_.nodes.push_back(n);
            selected_node_ = static_cast<int>(draft_.nodes.size()) - 1;
        }

        ImGui::Separator();
        ImGui::TextDisabled("%s", tr("Selected Control", "Kontrol Terpilih"));

        if (selected_node_ == -2 && draft_.mouse_move_map.enabled) {
            ImGui::Text("FPS Aim Lock");
            std::string btn = (rebind_target_ == RebindTarget::SwitchKey)
                                  ? tr("Press any key...", "Tekan tombol...")
                                  : (std::string(tr("Switch Key: ", "Tombol Kunci: ")) + binding_label(draft_.switch_key));
            if (ImGui::Button(btn.c_str(), ImVec2(-1, 26))) {
                rebind_target_ = RebindTarget::SwitchKey;
            }
            ImGui::SliderFloat("Sens X", &draft_.mouse_move_map.speed_ratio_x, 0.1f, 5.0f, "%.2f");
            ImGui::SliderFloat("Sens Y", &draft_.mouse_move_map.speed_ratio_y, 0.1f, 5.0f, "%.2f");
            bool eye_en = draft_.mouse_move_map.small_eyes.enabled;
            if (ImGui::Checkbox(tr("Free-Look (Eye)", "Lihat Sekeliling (Mata)"), &eye_en)) {
                draft_.mouse_move_map.small_eyes.enabled = eye_en;
                if (eye_en && !draft_.mouse_move_map.small_eyes.key.is_valid()) {
                    draft_.mouse_move_map.small_eyes.key = parse_qt_key("Key_Alt");
                    draft_.mouse_move_map.small_eyes.pos = {0.80f, 0.30f};
                }
            }
            if (ImGui::Button(tr("Delete Aim Lock", "Hapus Aim Lock"), ImVec2(-1, 26))) {
                draft_.mouse_move_map.enabled = false;
                selected_node_ = -1;
            }
        } else if (selected_node_ == -3 && draft_.mouse_move_map.enabled && draft_.mouse_move_map.small_eyes.enabled) {
            ImGui::Text("%s", tr("Free-Look (Eye)", "Lihat Sekeliling (Mata)"));
            std::string btn = (rebind_target_ == RebindTarget::SmallEyesKey)
                                  ? tr("Press any key...", "Tekan tombol...")
                                  : (std::string(tr("Key: ", "Tombol: ")) + binding_label(draft_.mouse_move_map.small_eyes.key));
            if (ImGui::Button(btn.c_str(), ImVec2(-1, 26))) {
                rebind_target_ = RebindTarget::SmallEyesKey;
            }
            if (ImGui::Button(tr("Disable Free-Look", "Matikan Free-Look"), ImVec2(-1, 26))) {
                draft_.mouse_move_map.small_eyes.enabled = false;
                selected_node_ = -1;
            }
        } else if (selected_node_ >= 0 && selected_node_ < static_cast<int>(draft_.nodes.size())) {
            auto &n = draft_.nodes[selected_node_];
            if (n.type == NodeType::SteerWheel) {
                ImGui::Text("%s", tr("WASD Joystick", "Joystick WASD"));
                float rad = n.left_offset;
                if (ImGui::SliderFloat("Radius", &rad, 0.03f, 0.28f, "%.2f")) {
                    float aspect = std::clamp(video_rect.w / std::max(1.0f, video_rect.h), 0.4f, 3.0f);
                    n.left_offset = n.right_offset = rad;
                    n.up_offset = n.down_offset = std::clamp(rad * aspect, 0.03f, 0.45f);
                }
                auto rebind_btn = [&](const char *lbl, RebindTarget t, const KeyBinding &kb) {
                    std::string s = (rebind_target_ == t) ? tr("Press key...", "Tekan tombol...") : (std::string(lbl) + ": " + binding_label(kb));
                    if (ImGui::Button(s.c_str(), ImVec2(-1, 22))) rebind_target_ = t;
                };
                rebind_btn(tr("Up", "Atas"), RebindTarget::SteerUp, n.up_key);
                rebind_btn(tr("Down", "Bawah"), RebindTarget::SteerDown, n.down_key);
                rebind_btn(tr("Left", "Kiri"), RebindTarget::SteerLeft, n.left_key);
                rebind_btn(tr("Right", "Kanan"), RebindTarget::SteerRight, n.right_key);
            } else if (n.type == NodeType::ClickMulti) {
                ImGui::Text(tr("Multi-Tap (%zu steps)", "Multi-Tap (%zu langkah)"), n.click_nodes.size());
                std::string btn = (rebind_target_ == RebindTarget::NodeKey)
                                      ? tr("Press any key...", "Tekan tombol...")
                                      : (std::string(tr("Key: ", "Tombol: ")) + binding_label(n.key));
                if (ImGui::Button(btn.c_str(), ImVec2(-1, 26))) {
                    rebind_target_ = RebindTarget::NodeKey;
                }
                for (size_t j = 0; j < n.click_nodes.size(); ++j) {
                    ImGui::PushID(static_cast<int>(j));
                    std::string dlbl = std::string(tr("Step #", "Langkah #")) + std::to_string(j + 1) + " ms";
                    ImGui::SetNextItemWidth(120.0f);
                    ImGui::DragInt(dlbl.c_str(), &n.click_nodes[j].delay_ms, 5, 0, 5000);
                    ImGui::PopID();
                }
                if (ImGui::Button(tr("+ Step", "+ Langkah"), ImVec2(108, 24))) {
                    NormPos p = n.click_nodes.empty() ? NormPos{0.5f, 0.5f}
                                                      : NormPos{std::min(0.95f, n.click_nodes.back().pos.x + 0.06f),
                                                                n.click_nodes.back().pos.y};
                    n.click_nodes.push_back({80, p});
                    selected_sub_idx_ = static_cast<int>(n.click_nodes.size()) - 1;
                }
                ImGui::SameLine();
                if (ImGui::Button(tr("- Step", "- Langkah"), ImVec2(108, 24)) && n.click_nodes.size() > 1) {
                    n.click_nodes.pop_back();
                    if (selected_sub_idx_ >= static_cast<int>(n.click_nodes.size())) {
                        selected_sub_idx_ = static_cast<int>(n.click_nodes.size()) - 1;
                    }
                }
            } else {
                const char *type_lbl = (n.type == NodeType::Drag)
                    ? tr("Swipe / Drag", "Geser / Drag")
                    : (n.type == NodeType::ClickTwice
                        ? tr("Hold-Toggle (2x Tap)", "Tahan-Toggle (2x Tap)")
                        : (n.type == NodeType::MobaSkill
                            ? tr("MOBA Skill Aim", "Skill Aim MOBA")
                            : tr("Tap / Click", "Ketuk / Tap")));
                ImGui::Text("%s", type_lbl);
                std::string btn = (rebind_target_ == RebindTarget::NodeKey)
                                      ? tr("Press any key...", "Tekan tombol...")
                                      : (std::string(tr("Key: ", "Tombol: ")) + binding_label(n.key));
                if (ImGui::Button(btn.c_str(), ImVec2(-1, 26))) {
                    rebind_target_ = RebindTarget::NodeKey;
                }
                if (n.type == NodeType::Drag) {
                    ImGui::SliderFloat(tr("Speed", "Kecepatan"), &n.drag_speed, 0.2f, 4.0f, "%.1f");
                } else if (n.type == NodeType::MobaSkill) {
                    ImGui::SliderFloat(tr("Aim Range", "Jarak Aim"), &n.skill_range, 0.05f, 0.30f, "%.2f");
                } else if (n.type == NodeType::Click) {
                    if (ImGui::Checkbox(tr("Drag camera on fire", "Geser kamera saat tembak"), &n.drag_fire)) {
                        n.has_drag_fire = true;
                    }
                }
            }
            if (ImGui::Button(tr("Delete Node (Del)", "Hapus Node (Del)"), ImVec2(-1, 26))) {
                draft_.nodes.erase(draft_.nodes.begin() + selected_node_);
                selected_node_ = -1;
            }
        } else {
            ImGui::TextWrapped("%s", tr("Click any node on screen to configure or drag it.",
                                        "Klik node mana saja di layar untuk mengatur atau menggesernya."));
        }

        ImGui::Separator();
        ImGui::TextDisabled("%s", tr("Crosshair", "Crosshair"));
        bool ch_changed = false;
        if (ImGui::Checkbox(tr("Show Crosshair", "Tampilkan Crosshair"), &ui_cfg.show_crosshair)) {
            ch_changed = true;
        }
        if (ui_cfg.show_crosshair) {
            const char *ch_styles[] = {"Plus (+)", "Dot", "Circle + Dot", "Tactical", "Chevron"};
            const char *ch_colors[] = {
                tr("Green", "Hijau"), tr("Cyan", "Sian"), tr("Amber", "Kuning"),
                tr("Red", "Merah"), tr("White", "Putih")
            };
            ImGui::SetNextItemWidth(-1);
            if (ImGui::Combo("##ChStyle", &ui_cfg.crosshair_style, ch_styles, IM_ARRAYSIZE(ch_styles))) {
                ch_changed = true;
            }
            ImGui::SetNextItemWidth(-1);
            if (ImGui::Combo("##ChColor", &ui_cfg.crosshair_color, ch_colors, IM_ARRAYSIZE(ch_colors))) {
                ch_changed = true;
            }
            ImGui::SetNextItemWidth(-1);
            if (ImGui::SliderFloat("##ChSize", &ui_cfg.crosshair_size, 6.0f, 28.0f, tr("Size: %.0f px", "Ukuran: %.0f px"))) {
                ch_changed = true;
            }
        }
        if (ch_changed) {
            save_ui_config(ui_cfg);
        }

        ImGui::Separator();
        ImGui::TextDisabled("%s", tr("Profile", "Profil"));
        ImGui::InputText("##ProfName", name_buf_, sizeof(name_buf_));
        ImGui::TextDisabled("%s", tr("Auto-switch Package (optional)", "Paket Auto-Switch (opsional)"));
        ImGui::InputTextWithHint("##ProfPkg", "com.mobile.legends", pkg_buf_, sizeof(pkg_buf_));

        auto do_save = [&]() {
            std::string nm;
            std::string err;
            if (!validate_profile_name(name_buf_, nm, ui_cfg.language == 1, err)) {
                status_msg_ = err;
                return;
            }
            confirm_delete_ = false;
            std::snprintf(name_buf_, sizeof(name_buf_), "%s", nm.c_str());
            draft_.name = nm;
            draft_.package_name = pkg_buf_;
            fs::path path = get_profiles_dir_path() / path_from_utf8(nm + ".json");
            draft_.file_path = path_to_utf8(path);
            if (save_profile(draft_.file_path, draft_)) {
                status_msg_ = std::string(tr("Saved ", "Tersimpan ")) + nm + ".json";
                if (on_saved) on_saved(draft_);
            } else {
                status_msg_ = tr("Error: could not write file", "Error: gagal menulis file");
            }
        };

        if (ImGui::Button(tr("Save", "Simpan"), ImVec2(108, 28))) do_save();
        ImGui::SameLine();
        if (ImGui::Button(tr("New", "Baru"), ImVec2(108, 28))) {
            confirm_delete_ = false;
            draft_ = KeyMapProfile{};
            draft_.name = "new_profile";
            draft_.switch_key = parse_qt_key("Key_QuoteLeft");
            std::snprintf(name_buf_, sizeof(name_buf_), "%s", draft_.name.c_str());
            pkg_buf_[0] = '\0';
            selected_node_ = -1;
            status_msg_ = tr("New empty profile", "Profil baru kosong");
        }
        if (ImGui::Button(tr("Duplicate", "Duplikat"), ImVec2(108, 26))) {
            confirm_delete_ = false;
            std::string base = name_buf_;
            if (base.empty()) base = "profile";
            std::string copy_name = base + "_copy";
            if (copy_name.size() > 64) copy_name.resize(64);
            std::snprintf(name_buf_, sizeof(name_buf_), "%s", copy_name.c_str());
            do_save();
        }
        ImGui::SameLine();
        const char *del_lbl = confirm_delete_
            ? tr("Confirm Del?", "Yakin Hapus?")
            : tr("Delete", "Hapus");
        if (ImGui::Button(del_lbl, ImVec2(108, 26))) {
            if (!draft_.file_path.empty()) {
                if (!confirm_delete_) {
                    confirm_delete_ = true;
                    status_msg_ = tr("Click again to delete file", "Klik lagi untuk hapus file");
                } else {
                    std::error_code ec;
                    fs::path fp = path_from_utf8(draft_.file_path);
                    bool removed = fs::remove(fp, ec);
                    confirm_delete_ = false;
                    if (removed) {
                        std::string old_name = draft_.name;
                        draft_.file_path.clear();
                        status_msg_ = std::string(tr("Deleted ", "Dihapus ")) + old_name;
                        if (on_deleted) on_deleted(old_name);
                    } else {
                        status_msg_ = tr("Could not delete file", "Gagal menghapus file");
                    }
                }
            }
        }
        if (ImGui::Button(tr("Reload", "Muat Ulang"), ImVec2(108, 26))) {
            confirm_delete_ = false;
            if (!draft_.file_path.empty()) {
                KeyMapProfile reloaded;
                if (load_profile(draft_.file_path, reloaded)) {
                    draft_ = reloaded;
                    std::snprintf(pkg_buf_, sizeof(pkg_buf_), "%s", draft_.package_name.c_str());
                    selected_node_ = -1;
                    status_msg_ = tr("Reloaded", "Dimuat ulang");
                }
            }
        }
        ImGui::SameLine();
        if (ImGui::Button(tr("Done", "Selesai"), ImVec2(108, 26))) {
            confirm_delete_ = false;
            close();
        }

        if (!status_msg_.empty()) {
            ImGui::TextWrapped("%s", status_msg_.c_str());
        }
    }
    ImGui::End();
    if (!keep_open) {
        close();
    }
}

} // namespace dex_km

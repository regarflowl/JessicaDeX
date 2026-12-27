#include "dex_ui.h"
#include "adb_probe.h"
#include "ui_theme.h"
#include "keymapper/keymap_loader.h"

#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlrenderer3.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace {

// Persistent string buffers for options populated by the launcher
std::string g_opt_serial;
std::string g_opt_new_display;
std::string g_opt_max_fps;
std::string g_opt_record_file;

} // namespace

using namespace dex_ui;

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
    bool enable_record = false;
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

    // Android 11+ Wireless Debugging (adb pair) modal state
    char pair_addr_buf[64] = {};
    char pair_code_buf[16] = {};
    std::mutex pair_mtx;
    std::string pair_status;
    std::atomic<bool> pair_running{false};
    std::thread pair_thread;
    bool open_pair_modal = false;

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
        int wait_ms = (active_frames > 0 || wifi_connecting.load() || pair_running.load()) ? 16 : 100;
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

            dl->AddRectFilled(ImVec2(0, 0), ImVec2(rail_w, H), g_theme.rail_bg);
            dl->AddLine(ImVec2(rail_w, 0.0f), ImVec2(rail_w, H), g_theme.divider, 1.0f);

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
                    draw_raised_box(dl, p0, ImVec2(p0.x + sz.x, p0.y + sz.y),
                                    g_theme.light ? g_theme.rail_sel : g_theme.accent_soft,
                                    kRadiusMd,
                                    g_theme.light ? g_theme.card_rim : g_theme.accent_ring,
                                    0.9f);
                } else if (ht > 0.02f) {
                    draw_raised_box(dl, p0, ImVec2(p0.x + sz.x, p0.y + sz.y),
                                    lerp_col(g_theme.rail_bg, g_theme.rail_hov, ht),
                                    kRadiusMd, g_theme.card_rim, 0.45f * ht);
                }

                ImU32 icol = sel ? g_theme.accent_hov : g_theme.icon_muted;
                draw_icon(dl, fonts.icons, icon, ImVec2(p0.x + 18.0f, p0.y + sz.y * 0.5f), kIconSize, icol);

                ImGui::PushFont(sel ? fonts.semibold : fonts.body);
                ImU32 tcol = sel ? g_theme.text_pri : g_theme.text_sec;
                ImVec2 tsz = ImGui::CalcTextSize(name);
                dl->AddText(ImVec2(p0.x + 36.0f, p0.y + (sz.y - tsz.y) * 0.5f), tcol, name);
                ImGui::PopFont();
            };

            draw_rail_item(0, "##RailDeX", VecIcon::Monitor, "Samsung DeX", 64.0f);
            draw_rail_item(1, "##RailGame", VecIcon::Gamepad, "Gaming", 108.0f);

            // --- Left Rail: Wireless ADB + Device Status (bottom-aligned with right footer at H - 20) ---
            const float bottom_pad = 20.0f;
            float multi_dev_extra = (devices.size() > 1) ? 30.0f : 0.0f;
            float dev_card_h = 58.0f + multi_dev_extra;
            float dev_card_top = H - bottom_pad - dev_card_h;
            float wifi_y = dev_card_top - 78.0f;
            ImGui::SetCursorScreenPos(ImVec2(14.0f, wifi_y));
            ImGui::PushFont(fonts.small);
            ImGui::TextColored(g_theme.muted_vec, "Wireless ADB");
            ImGui::PopFont();

            ImGui::SetCursorScreenPos(ImVec2(rail_w - 52.0f, wifi_y - 2.0f));
            if (draw_action_button("##PairOpenBtn", tr(lang, "Pair", "Pair"),
                                   ImVec2(38.0f, 18.0f), false, fonts.small, anims)) {
                open_pair_modal = true;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", tr(lang,
                    "Pair Android 11+ Wireless Debugging (IP:Port + 6-digit code)",
                    "Pairing Wireless Debugging Android 11+ (IP:Port + kode 6 digit)"));
            }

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
                    ImGui::TextColored(g_theme.success_vec,
                                       "%s", tr(lang, "Connected", "Terhubung"));
                } else if (cur_wifi_status == "connecting") {
                    ImGui::TextColored(g_theme.muted_vec,
                                       "%s", tr(lang, "Connecting...", "Menyambungkan..."));
                } else if (cur_wifi_status == "invalid") {
                    ImGui::TextColored(g_theme.danger_vec,
                                       "%s", tr(lang, "Invalid address", "Alamat tidak valid"));
                } else {
                    ImGui::TextColored(g_theme.danger_vec,
                                       "%s", tr(lang, "Failed", "Gagal"));
                }
                ImGui::PopFont();
            }

            // --- Left Rail Bottom: Real-time Device Status card (3D raised, aligned with footer) ---
            float dev_y = dev_card_top + 10.0f;
            draw_raised_box(dl, ImVec2(12.0f, dev_card_top), ImVec2(rail_w - 12.0f, H - bottom_pad),
                            g_theme.dev_card_bg, kRadiusMd, g_theme.card_rim, 1.0f);

            bool connected = (selected_dev >= 0 && selected_dev < static_cast<int>(devices.size()));
            dl->AddCircleFilled(ImVec2(24.0f, dev_y + 7.0f), 3.5f,
                                connected ? g_theme.success : g_theme.warning, 12);

            ImGui::PushFont(fonts.semibold);
            std::string dev_title = connected ? devices[selected_dev].model : tr(lang, "No device", "Belum terhubung");
            dl->AddText(ImVec2(34.0f, dev_y), g_theme.text_pri, dev_title.c_str());
            ImGui::PopFont();

            if (connected) {
                const bool is_wifi = devices[selected_dev].is_wifi;
                const char *conn_tag = is_wifi ? "Wi-Fi" : "USB";
                ImGui::PushFont(fonts.small);
                ImVec2 tsz = ImGui::CalcTextSize(conn_tag);
                ImGui::PopFont();
                float bw = tsz.x + 10.0f;
                float bh = tsz.y + 4.0f;
                draw_status_badge(dl, fonts.small, ImVec2(rail_w - 20.0f - bw, dev_y - 1.0f),
                                  ImVec2(bw, bh), conn_tag,
                                  is_wifi ? g_theme.accent_hov : g_theme.text_sec,
                                  is_wifi ? g_theme.accent_soft : g_theme.ctrl_bg,
                                  is_wifi ? g_theme.accent_ring : g_theme.card_rim);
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

            // --- Right Configuration Pane ---
            const float px = rail_w + 28.0f;
            const float pw = W - rail_w - 56.0f;
            const float ctl_w = 216.0f;
            const float ctl_x = px + pw - ctl_w;

            ImGui::SetCursorScreenPos(ImVec2(px, 22.0f));
            ImGui::PushFont(fonts.title);
            ImGui::TextColored(g_theme.title_vec, preset_mode == 0 ? "Samsung DeX" : "Gaming");
            ImGui::PopFont();

            const float icon_sz = 30.0f;
            const float icon_gap = 6.0f;
            ImVec2 pal_pos(W - 28.0f - icon_sz * 3.0f - icon_gap * 2.0f, 18.0f);
            ImVec2 thm_pos(W - 28.0f - icon_sz * 2.0f - icon_gap, 18.0f);
            ImVec2 lng_pos(W - 28.0f - icon_sz, 18.0f);

            ImGui::SetCursorScreenPos(pal_pos);
            if (draw_icon_button("##PaletteBtn", VecIcon::Palette, ImVec2(icon_sz, icon_sz),
                                 fonts.icons, anims, true, true,
                                 tr(lang, "Accent color", "Warna aksen"))) {
                ImGui::OpenPopup("##PalettePopup");
            }
            ImGui::SetCursorScreenPos(thm_pos);
            if (draw_icon_button("##ThemeBtn", light_theme ? VecIcon::Moon : VecIcon::Sun,
                                 ImVec2(icon_sz, icon_sz), fonts.icons, anims, false, true,
                                 light_theme ? tr(lang, "Switch to Dark theme", "Ganti ke tema Gelap")
                                             : tr(lang, "Switch to Light theme", "Ganti ke tema Terang"))) {
                light_theme = !light_theme;
                saved_cfg.light_theme = light_theme;
                apply_native_theme(light_theme, accent_idx, win);
                dex_km::save_ui_config(saved_cfg);
            }
            ImGui::SetCursorScreenPos(lng_pos);
            if (draw_icon_button("##LangIconBtn", VecIcon::Globe, ImVec2(icon_sz, icon_sz),
                                 fonts.icons, anims, false, true,
                                 lang == 0 ? "Language: English (click for Indonesia)"
                                           : "Bahasa: Indonesia (klik untuk English)")) {
                lang = 1 - lang;
                saved_cfg.language = lang;
                dex_km::save_ui_config(saved_cfg);
            }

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

            bool show_custom_row = (preset_mode == 0 && res_idx == 7) || (preset_mode == 1 && gaming_res_idx == 5);
            int visible_rows = show_custom_row ? 6 : 5;
            float row_y = 68.0f;
            const float row_h = show_custom_row ? 42.0f : 48.0f;
            const float card_pad = 12.0f;
            float card_h = visible_rows * row_h + card_pad * 2.0f;
            ImVec2 c0(px - 14.0f, row_y - card_pad);
            ImVec2 c1(px + pw + 14.0f, row_y - card_pad + card_h);
            draw_raised_box(dl, c0, c1, g_theme.card_bg, kRadiusLg, g_theme.card_rim, 1.35f);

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
            const float ctl_off = (row_h - 28.0f) * 0.5f;
            const float sw_off = (row_h - 20.0f) * 0.5f;
            row_label(tr(lang, "Display", "Layar"), row_y);
            ImGui::SetCursorScreenPos(ImVec2(ctl_x, row_y + ctl_off));
            ImGui::SetNextItemWidth(ctl_w);
            if (preset_mode == 0) {
                ImGui::Combo("##ResCombo", &res_idx, dex_res_labels, IM_ARRAYSIZE(dex_res_labels));
            } else {
                ImGui::Combo("##GamingResCombo", &gaming_res_idx, gaming_res_labels, IM_ARRAYSIZE(gaming_res_labels));
            }
            row_y += row_h;

            if (preset_mode == 0 && res_idx == 7) {
                row_label(tr(lang, "Custom", "Kustom"), row_y);
                ImGui::SetCursorScreenPos(ImVec2(ctl_x, row_y + ctl_off));
                ImGui::SetNextItemWidth(ctl_w);
                ImGui::InputTextWithHint("##CustomDisp", "1920x1080/160", custom_disp_buf, sizeof(custom_disp_buf));
                row_y += row_h;
            } else if (preset_mode == 1 && gaming_res_idx == 5) {
                row_label(tr(lang, "Max size", "Ukuran maks"), row_y);
                ImGui::SetCursorScreenPos(ImVec2(ctl_x, row_y + ctl_off));
                ImGui::SetNextItemWidth(ctl_w);
                ImGui::InputTextWithHint("##GamingCustomSize", "e.g. 1440 (px)", gaming_custom_buf, sizeof(gaming_custom_buf),
                                         ImGuiInputTextFlags_CharsDecimal);
                row_y += row_h;
            }

            // Row 2: FPS
            int &cur_fps_idx = (preset_mode == 0) ? dex_fps_idx : gaming_fps_idx;
            int &cur_br_idx = (preset_mode == 0) ? dex_br_idx : gaming_br_idx;
            row_label("FPS", row_y);
            ImGui::SetCursorScreenPos(ImVec2(ctl_x, row_y + ctl_off));
            draw_segmented("##FpsSeg", fps_labels, 3, &cur_fps_idx, ctl_w, 28.0f);
            row_y += row_h;

            // Row 3: Bitrate
            row_label("Bitrate", row_y);
            ImGui::SetCursorScreenPos(ImVec2(ctl_x, row_y + ctl_off));
            draw_segmented("##BrSeg", br_labels, 4, &cur_br_idx, ctl_w, 28.0f);
            row_y += row_h;

            // Row 4: Audio + Record (MP4)
            row_label("Audio", row_y);
            ImGui::SetCursorScreenPos(ImVec2(ctl_x, row_y + sw_off));
            draw_native_switch("##AudioSw", &enable_audio, anims);
            {
                const char *rec_lbl = tr(lang, "Record", "Rekam");
                ImVec2 rsz = ImGui::CalcTextSize(rec_lbl);
                dl->AddText(ImVec2(px + pw - 36.0f - 10.0f - rsz.x, row_y + (row_h - rsz.y) * 0.5f),
                            enable_record ? g_theme.danger : g_theme.text_sec, rec_lbl);
                ImGui::SetCursorScreenPos(ImVec2(px + pw - 36.0f, row_y + sw_off));
                draw_native_switch("##RecordSw", &enable_record, anims);
            }
            row_y += row_h;

            // Row 5: Phone screen (On / Dim / Off)
            int &cur_screen_mode = (preset_mode == 0) ? dex_screen_mode : gaming_screen_mode;
            const char *screen_mode_labels[] = {
                tr(lang, "On", "Nyala"),
                tr(lang, "Dim", "Redup"),
                tr(lang, "Off", "Mati"),
            };
            row_label(tr(lang, "Phone screen", "Layar HP"), row_y);
            ImGui::SetCursorScreenPos(ImVec2(ctl_x, row_y + ctl_off));
            draw_segmented("##ScreenSeg", screen_mode_labels, 3, &cur_screen_mode, ctl_w, 28.0f);
            row_y += row_h;

            if (preset_mode == 1 && gaming_screen_mode == 2) {
                ImGui::SetCursorScreenPos(ImVec2(px - 10.0f, H - 56.0f));
                ImGui::PushFont(fonts.small);
                ImGui::PushTextWrapPos(W - 220.0f);
                ImGui::TextColored(g_theme.warning_vec, "%s",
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
                    ImGui::TextColored(g_theme.warning_vec, "%s",
                                       tr(lang,
                                          "Note: DeX tested on Samsung One UI 9.0 (API 37).",
                                          "Info: DeX teruji di Samsung One UI 9.0 (API 37)."));
                    ImGui::PopTextWrapPos();
                    ImGui::PopFont();
                }
            }

            // Footer action bar (bottom-aligned with left rail Device card at H - 20)
            const float btn_h = 32.0f;
            const float start_w = 104.0f;
            const float cancel_w = 78.0f;
            float btn_y = H - bottom_pad - btn_h;

            ImGui::SetCursorScreenPos(ImVec2(W - 28.0f - start_w - 10.0f - cancel_w, btn_y));
            if (draw_action_button("##CancelBtn", tr(lang, "Cancel", "Batal"), ImVec2(cancel_w, btn_h), false, fonts.body, anims)) {
                launched = false;
                running = false;
            }
            ImGui::SetCursorScreenPos(ImVec2(W - 28.0f - start_w, btn_y));
            if (draw_action_button("##StartBtn", tr(lang, "Start", "Mulai"), ImVec2(start_w, btn_h), true, fonts.semibold, anims)) {
                try_launch();
            }

            // In-launcher modal popups
            if (open_nonroot_modal) {
                ImGui::OpenPopup("##NonRootDeXModal");
                open_nonroot_modal = false;
            }
            if (open_nodev_modal) {
                ImGui::OpenPopup("##NoDevModal");
                open_nodev_modal = false;
            }
            if (open_pair_modal) {
                {
                    std::lock_guard<std::mutex> plk(pair_mtx);
                    pair_status.clear();
                }
                ImGui::OpenPopup("##WifiPairModal");
                open_pair_modal = false;
            }

            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18.0f, 16.0f));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 8.0f);

            // Wireless ADB Pair modal (Android 11+ Wireless Debugging)
            ImGui::SetNextWindowPos(ImVec2(W * 0.5f, H * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
            ImGui::SetNextWindowSize(ImVec2(370.0f, 0.0f), ImGuiCond_Always);
            if (ImGui::BeginPopupModal("##WifiPairModal", nullptr,
                                       ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove)) {
                ImGui::PushFont(fonts.title);
                ImGui::TextColored(g_theme.title_vec, "%s",
                                   tr(lang, "Wireless ADB Pair", "Pairing Wireless ADB"));
                ImGui::PopFont();
                ImGui::Spacing();
                ImGui::PushFont(fonts.small);
                ImGui::PushTextWrapPos(334.0f);
                ImGui::TextColored(g_theme.muted_vec, "%s",
                                   tr(lang,
                                      "Phone: Developer Options > Wireless debugging > Pair device with pairing code.",
                                      "HP: Opsi Pengembang > Wireless debugging > Pasangkan perangkat dengan kode."));
                ImGui::PopTextWrapPos();
                ImGui::PopFont();
                ImGui::Spacing();

                ImGui::Text("%s", tr(lang, "Pairing IP:Port", "IP:Port Pairing"));
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::InputTextWithHint("##PairAddr", "192.168.1.5:37123", pair_addr_buf, sizeof(pair_addr_buf));
                ImGui::Spacing();

                ImGui::Text("%s", tr(lang, "6-digit pairing code", "Kode pairing 6 digit"));
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::InputTextWithHint("##PairCode", "123456", pair_code_buf, sizeof(pair_code_buf),
                                         ImGuiInputTextFlags_CharsDecimal);

                std::string cur_pair_status;
                {
                    std::lock_guard<std::mutex> plk(pair_mtx);
                    cur_pair_status = pair_status;
                }
                if (!cur_pair_status.empty()) {
                    ImGui::Spacing();
                    ImGui::PushFont(fonts.small);
                    if (cur_pair_status == "ok") {
                        ImGui::TextColored(g_theme.success_vec, "%s",
                                           tr(lang, "Paired! Now enter the Wireless debugging IP:Port in Link.",
                                              "Berhasil! Sekarang masukkan IP:Port Wireless debugging di Konek."));
                    } else if (cur_pair_status == "pairing") {
                        ImGui::TextColored(g_theme.muted_vec, "%s", tr(lang, "Pairing...", "Menyandingkan..."));
                    } else if (cur_pair_status == "bad_addr") {
                        ImGui::TextColored(g_theme.danger_vec, "%s",
                                           tr(lang, "Invalid IP:Port (port required).", "IP:Port tidak valid (port wajib)."));
                    } else if (cur_pair_status == "bad_code") {
                        ImGui::TextColored(g_theme.danger_vec, "%s",
                                           tr(lang, "Pairing code must be 6 digits.", "Kode pairing harus 6 digit."));
                    } else {
                        ImGui::TextColored(g_theme.danger_vec, "%s",
                                           tr(lang, "Pairing failed. Check IP:Port and code.",
                                              "Pairing gagal. Cek IP:Port dan kode."));
                    }
                    ImGui::PopFont();
                }

                ImGui::Spacing();
                ImGui::Spacing();
                float bw_cancel = 78.0f;
                float bw_pair = 92.0f;
                ImGui::SetCursorPosX(370.0f - 18.0f - bw_pair - 8.0f - bw_cancel);
                if (draw_action_button("##PairCloseBtn", tr(lang, "Close", "Tutup"),
                                       ImVec2(bw_cancel, 30.0f), false, fonts.body, anims)) {
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine(0.0f, 8.0f);
                if (draw_action_button("##PairRunBtn",
                                       pair_running.load() ? "..." : tr(lang, "Pair", "Pair"),
                                       ImVec2(bw_pair, 30.0f), true, fonts.semibold, anims)
                    && !pair_running.load()) {
                    std::string paddr = pair_addr_buf;
                    std::string pcode = pair_code_buf;
                    trim_ws(paddr);
                    trim_ws(pcode);
                    if (paddr.find(':') == std::string::npos || !is_valid_wifi_addr(paddr)) {
                        std::lock_guard<std::mutex> plk(pair_mtx);
                        pair_status = "bad_addr";
                    } else if (!is_valid_pair_code(pcode)) {
                        std::lock_guard<std::mutex> plk(pair_mtx);
                        pair_status = "bad_code";
                    } else {
                        if (pair_thread.joinable()) {
                            pair_thread.join();
                        }
                        pair_running.store(true);
                        {
                            std::lock_guard<std::mutex> plk(pair_mtx);
                            pair_status = "pairing";
                        }
                        pair_thread = std::thread([&, paddr, pcode]() {
                            std::string out = run_adb_argv({"pair", paddr, pcode}, 6000, &stop_probe);
                            bool ok = (out.find("Successfully paired") != std::string::npos ||
                                       out.find("paired to") != std::string::npos);
                            {
                                std::lock_guard<std::mutex> plk(pair_mtx);
                                pair_status = ok ? "ok" : "err";
                            }
                            pair_running.store(false);
                        });
                    }
                }
                ImGui::EndPopup();
            }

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
    if (pair_thread.joinable()) {
        pair_thread.join();
    }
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
    if (enable_record) {
        std::filesystem::path rdir = dex_km::get_exe_dir_path() / "recordings";
        std::error_code rec_ec;
        std::filesystem::create_directories(rdir, rec_ec);
        std::time_t now_t = std::time(nullptr);
        std::tm tm_now{};
#ifdef _WIN32
        localtime_s(&tm_now, &now_t);
#else
        localtime_r(&now_t, &tm_now);
#endif
        char rname[64];
        std::snprintf(rname, sizeof(rname), "JessicaDeX-%04d%02d%02d-%02d%02d%02d.mp4",
                      tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday,
                      tm_now.tm_hour, tm_now.tm_min, tm_now.tm_sec);
        g_opt_record_file = dex_km::path_to_utf8(rdir / rname);
        opts->record_filename = g_opt_record_file.c_str();
        opts->record_format = SC_RECORD_FORMAT_MP4;
    } else {
        opts->record_filename = nullptr;
    }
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

} // extern "C"

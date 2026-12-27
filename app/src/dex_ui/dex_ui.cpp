#include "dex_ui.h"
#include "adb_probe.h"
#include "ui_theme.h"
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
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;
using namespace dex_ui;

namespace {

static constexpr int kSidebarWidth = 38;
static bool g_return_to_launcher = false;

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
    bool recording_active = false;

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

// Background foreground-package poller for automatic per-game profile switching
static std::mutex g_pkg_mtx;
static std::condition_variable g_pkg_cv;
static std::atomic<bool> g_pkg_stop{false};
static std::thread g_pkg_thread;
static std::string g_pkg_serial;
static std::unordered_map<std::string, int> g_pkg_to_profile_idx;
static int g_pending_auto_profile_idx = -1;
static std::string g_last_auto_pkg;

static void stop_pkg_poller() {
    g_pkg_stop.store(true);
    g_pkg_cv.notify_all();
    if (g_pkg_thread.joinable()) {
        g_pkg_thread.join();
    }
    g_pkg_stop.store(false);
    std::lock_guard<std::mutex> lk(g_pkg_mtx);
    g_pending_auto_profile_idx = -1;
    g_last_auto_pkg.clear();
}

static void start_pkg_poller(const std::string &serial) {
    stop_pkg_poller();
    g_pkg_serial = serial;
    g_pkg_thread = std::thread([]() {
        while (!g_pkg_stop.load()) {
            bool has_rules = false;
            {
                std::lock_guard<std::mutex> lk(g_pkg_mtx);
                has_rules = !g_pkg_to_profile_idx.empty();
            }
            if (has_rules) {
                std::string pkg = probe_foreground_package(g_pkg_serial, &g_pkg_stop);
                if (!g_pkg_stop.load() && !pkg.empty()) {
                    std::lock_guard<std::mutex> lk(g_pkg_mtx);
                    if (pkg != g_last_auto_pkg) {
                        g_last_auto_pkg = pkg;
                        auto it = g_pkg_to_profile_idx.find(pkg);
                        if (it != g_pkg_to_profile_idx.end()) {
                            g_pending_auto_profile_idx = it->second;
                        }
                    }
                }
            }
            std::unique_lock<std::mutex> lk(g_pkg_mtx);
            g_pkg_cv.wait_for(lk, std::chrono::milliseconds(2500), []() {
                return g_pkg_stop.load();
            });
        }
    });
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

static void open_user_subdir(const char *subdir) {
    fs::path dir = dex_km::get_exe_dir_path() / subdir;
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

static void open_screenshots_dir() { open_user_subdir("screenshots"); }
static void open_recordings_dir()  { open_user_subdir("recordings"); }

static void refresh_profiles() {
    g_ui.profile_files = dex_km::list_profile_files();
    g_ui.selected_profile_idx = -1;
    std::unordered_map<std::string, int> pkg_map;
    if (g_ui.profile_files.empty()) {
        std::lock_guard<std::mutex> lk(g_pkg_mtx);
        g_pkg_to_profile_idx.clear();
        return;
    }

    for (size_t i = 0; i < g_ui.profile_files.size(); ++i) {
        std::string stem = dex_km::path_to_utf8(dex_km::path_from_utf8(g_ui.profile_files[i]).stem());
        if (!g_ui.cfg.active_profile.empty() && stem == g_ui.cfg.active_profile) {
            g_ui.selected_profile_idx = static_cast<int>(i);
        }
        dex_km::KeyMapProfile meta;
        if (dex_km::load_profile(g_ui.profile_files[i], meta) && !meta.package_name.empty()) {
            pkg_map[meta.package_name] = static_cast<int>(i);
        }
    }
    {
        std::lock_guard<std::mutex> lk(g_pkg_mtx);
        g_pkg_to_profile_idx = std::move(pkg_map);
    }
    if (g_ui.selected_profile_idx < 0) {
        g_ui.selected_profile_idx = 0;
    }
    dex_km::KeyMapProfile p;
    if (dex_km::load_profile(g_ui.profile_files[g_ui.selected_profile_idx], p)) {
        dex_km::KeymapperEngine::instance().set_profile(p);
    }
}

} // namespace

extern "C" {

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
    g_ui.recording_active = (opts && opts->record_filename != nullptr);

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
    if (!g_ui.dex_mode) {
        start_pkg_poller(opts && opts->serial ? opts->serial : "");
    }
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
    km.set_video_rect(vrect);

    // Apply pending automatic per-game profile switch (if editor is closed)
    if (!g_ui.dex_mode && !g_ui.editor.is_open()) {
        int auto_idx = -1;
        {
            std::lock_guard<std::mutex> lk(g_pkg_mtx);
            if (g_pending_auto_profile_idx >= 0) {
                auto_idx = g_pending_auto_profile_idx;
                g_pending_auto_profile_idx = -1;
            }
        }
        if (auto_idx >= 0 && auto_idx < static_cast<int>(g_ui.profile_files.size()) &&
            auto_idx != g_ui.selected_profile_idx) {
            dex_km::KeyMapProfile p;
            if (dex_km::load_profile(g_ui.profile_files[auto_idx], p)) {
                g_ui.selected_profile_idx = auto_idx;
                km.set_profile(p);
                g_ui.cfg.active_profile = p.name;
                dex_km::save_ui_config(g_ui.cfg);
                show_toast(std::string(tr(g_ui.cfg.language, "Auto profile: ", "Profil otomatis: ")) + p.name);
            }
        }
    }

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

    // 3. Collapsible Right Sidebar (Gaming Mode — unified with Launcher rail design tokens)
    if (!g_ui.show_sidebar) {
        // Native Samsung DeX Mode: unobstructed desktop
    } else if (g_ui.sidebar_collapsed) {
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - 20.0f, io.DisplaySize.y * 0.5f - 22.0f));
        ImGui::SetNextWindowSize(ImVec2(20.0f, 44.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, kRadiusSm);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));
        ImGuiWindowFlags f = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoSavedSettings;
        if (ImGui::Begin("##SidebarTab", nullptr, f)) {
            ImVec2 p = ImGui::GetCursorScreenPos();
            if (ImGui::InvisibleButton("##ExpandSb", ImVec2(20.0f, 44.0f))) {
                g_ui.sidebar_collapsed = false;
                g_ui.layout_dirty = true;
            }
            bool hov = ImGui::IsItemHovered();
            float ht = animate_id(g_ui.anim_state, ImGui::GetItemID(), hov ? 1.0f : 0.0f);
            ImDrawList *tdl = ImGui::GetWindowDrawList();
            ImU32 bg = lerp_col(g_theme.rail_bg, g_theme.ctrl_hov, ht);
            draw_raised_box(tdl, p, ImVec2(p.x + 20.0f, p.y + 44.0f), bg, kRadiusSm,
                            hov ? g_theme.accent_ring : g_theme.card_rim, 0.9f);
            draw_icon(tdl, g_ui.fonts.icons, VecIcon::Expand,
                      ImVec2(p.x + 10.0f, p.y + 22.0f), 12.0f,
                      hov ? g_theme.accent_hov : g_theme.icon_muted);
            if (hov) ImGui::SetTooltip("%s", tr(g_ui.cfg.language, "Show Sidebar", "Tampilkan Sidebar"));
        }
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(3);
    } else {
        float sb_x = io.DisplaySize.x - kSidebarWidth;
        float sb_h = io.DisplaySize.y;
        ImGui::SetNextWindowPos(ImVec2(sb_x, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(static_cast<float>(kSidebarWidth), sb_h));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(4.0f, 10.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 6.0f));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::ColorConvertU32ToFloat4(g_theme.rail_bg));
        ImGuiWindowFlags f = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoScrollbar;

        if (ImGui::Begin("##RightSidebar", nullptr, f)) {
            ImDrawList *dl = ImGui::GetWindowDrawList();
            dl->AddLine(ImVec2(sb_x, 0.0f), ImVec2(sb_x, sb_h), g_theme.divider, 1.0f);

            auto sb_divider = [&]() {
                ImVec2 cp = ImGui::GetCursorScreenPos();
                dl->AddLine(ImVec2(sb_x + 8.0f, cp.y + 3.0f),
                            ImVec2(sb_x + kSidebarWidth - 8.0f, cp.y + 3.0f),
                            g_theme.divider, 1.0f);
                ImGui::Dummy(ImVec2(0.0f, 7.0f));
            };

            auto sb_icon_btn = [&](const char *id, VecIcon icon, const char *tip, bool active = false) -> bool {
                const float bw = static_cast<float>(kSidebarWidth) - 8.0f;
                return draw_icon_button(id, icon, ImVec2(bw, kBtnHeight), g_ui.fonts.icons,
                                        g_ui.anim_state, active, false, tip, kIconSize);
            };

            int L = g_ui.cfg.language;

            // Group 1: Minimal core gaming actions (4 icons)
            if (sb_icon_btn("##SbKm", VecIcon::Keymap,
                            tr(L, "Game Controls (F1 Pause)", "Kontrol Game (F1 Jeda)"),
                            km.enabled() || g_ui.show_km_popover)) {
                g_ui.show_km_popover = !g_ui.show_km_popover;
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
            if (sb_icon_btn("##SbFs", VecIcon::Fullscreen,
                            tr(L, "Toggle Fullscreen (F11)", "Layar Penuh (F11)"), is_fullscreen)) {
                g_ui.pending_toggle_fullscreen = true;
                g_ui.layout_dirty = true;
            }
            if (sb_icon_btn("##SbSc", VecIcon::Camera,
                            tr(L, "Screenshot (Ctrl+Shift+S)", "Tangkapan Layar (Ctrl+Shift+S)"))) {
                SDL_FRect px_rect = video_rect ? *video_rect : SDL_FRect{0, 0, 0, 0};
                take_screenshot(px_rect);
            }

            // Group 2: Pinned Bottom (REC/FPS badges + Back / Home / Recent / Info / Hide)
            const float bottom_block_h = (g_ui.recording_active ? 26.0f : 0.0f) +
                                         (fps > 0.0f ? 26.0f : 0.0f) + 10.0f + 5.0f * (kBtnHeight + 6.0f) + 8.0f;
            float cur_y = ImGui::GetCursorPosY();
            float target_y = sb_h - bottom_block_h;
            if (target_y > cur_y + 4.0f) {
                ImGui::SetCursorPosY(target_y);
            } else {
                sb_divider();
            }

            if (g_ui.recording_active) {
                ImVec2 rp = ImGui::GetCursorScreenPos();
                float pill_w = static_cast<float>(kSidebarWidth) - 8.0f;
                draw_status_badge(dl, g_ui.fonts.small, ImVec2(sb_x + 4.0f, rp.y),
                                  ImVec2(pill_w, 20.0f), "REC",
                                  IM_COL32(255, 255, 255, 255), g_theme.danger, g_theme.danger);
                ImGui::InvisibleButton("##SbRecTip", ImVec2(pill_w, 20.0f));
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s", tr(L, "Recording session to recordings/ (stops on exit)",
                                                  "Merekam sesi ke recordings/ (berhenti saat keluar)"));
                }
            }

            if (fps > 0.0f) {
                char fps_txt[16];
                std::snprintf(fps_txt, sizeof(fps_txt), "%.0f", fps);
                ImVec2 fp = ImGui::GetCursorScreenPos();
                float pill_w = static_cast<float>(kSidebarWidth) - 8.0f;
                ImU32 fcol = (fps >= 55.0f) ? g_theme.success
                                            : (fps >= 30.0f ? g_theme.warning : g_theme.danger);
                draw_status_badge(dl, g_ui.fonts.small, ImVec2(sb_x + 4.0f, fp.y),
                                  ImVec2(pill_w, 20.0f), fps_txt, fcol, g_theme.ctrl_bg, g_theme.card_rim);
                ImGui::InvisibleButton("##SbFpsTip", ImVec2(pill_w, 20.0f));
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("Stream FPS: %.1f", fps);
                }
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
            if (sb_icon_btn("##SbSt", VecIcon::Settings, tr(L, "Session Info & Tools", "Info & Alat Sesi"), g_ui.show_settings_modal)) {
                g_ui.show_settings_modal = !g_ui.show_settings_modal;
            }
            if (sb_icon_btn("##SbCol", VecIcon::Collapse,
                            tr(L, "Hide Sidebar", "Sembunyikan Sidebar"))) {
                g_ui.sidebar_collapsed = true;
                g_ui.layout_dirty = true;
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
            if (draw_action_button("##EditKmBtn", tr(L, "Controls Editor", "Editor Kontrol"),
                                   ImVec2(224.0f, kBtnHeight), true, g_ui.fonts.semibold, g_ui.anim_state)) {
                g_ui.show_km_popover = false;
                g_ui.editor.open(km.profile());
            }
        }
        ImGui::End();
    }

    // 5. Session Info Modal (unified key-value layout matching Launcher card)
    if (g_ui.show_settings_modal) {
        int L = g_ui.cfg.language;
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f - 144.0f, io.DisplaySize.y * 0.5f - 110.0f), ImGuiCond_Appearing);
        ImGui::SetNextWindowSize(ImVec2(288.0f, 0.0f), ImGuiCond_Always);
        if (ImGui::Begin(tr(L, "Session Info", "Info Sesi"), &g_ui.show_settings_modal, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse)) {
            auto info_row = [&](const char *k, const char *v) {
                ImGui::TextColored(g_theme.muted_vec, "%s", k);
                ImVec2 vsz = ImGui::CalcTextSize(v);
                ImGui::SameLine(ImGui::GetContentRegionMax().x - vsz.x);
                ImGui::Text("%s", v);
            };
            char res_buf[32], fps_buf[24];
            std::snprintf(res_buf, sizeof(res_buf), "%ux%u", frame_size.width, frame_size.height);
            std::snprintf(fps_buf, sizeof(fps_buf), "%.1f", fps);
            info_row("Mode", g_ui.dex_mode ? "Samsung DeX" : "Gaming");
            info_row("Stream", res_buf);
            if (fps > 0.0f) info_row("FPS", fps_buf);
            info_row("Keymapper", km.enabled() ? tr(L, "On", "Aktif") : tr(L, "Off", "Mati"));
            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Spacing();
            float bw = ImGui::GetContentRegionAvail().x;
            float half_w = (bw - 8.0f) * 0.5f;
            if (draw_action_button("##ModalVolDnBtn", tr(L, "Vol -", "Vol -"),
                                   ImVec2(half_w, kBtnHeight), false, g_ui.fonts.body, g_ui.anim_state)) {
                send_keycode(AKEYCODE_VOLUME_DOWN);
            }
            ImGui::SameLine(0.0f, 8.0f);
            if (draw_action_button("##ModalVolUpBtn", tr(L, "Vol +", "Vol +"),
                                   ImVec2(half_w, kBtnHeight), false, g_ui.fonts.body, g_ui.anim_state)) {
                send_keycode(AKEYCODE_VOLUME_UP);
            }
            if (draw_action_button("##ModalPwBtn",
                                   g_ui.screen_power_on ? tr(L, "Turn off phone screen", "Matikan layar HP")
                                                        : tr(L, "Turn on phone screen", "Nyalakan layar HP"),
                                   ImVec2(bw, kBtnHeight), false, g_ui.fonts.body, g_ui.anim_state)) {
                send_display_power(!g_ui.screen_power_on);
            }
            if (draw_action_button("##ModalScDirBtn", tr(L, "Open screenshots folder", "Buka folder screenshot"),
                                   ImVec2(bw, kBtnHeight), false, g_ui.fonts.body, g_ui.anim_state)) {
                open_screenshots_dir();
            }
            if (draw_action_button("##ModalRecDirBtn", tr(L, "Open recordings folder", "Buka folder rekaman"),
                                   ImVec2(bw, kBtnHeight), false, g_ui.fonts.body, g_ui.anim_state)) {
                open_recordings_dir();
            }
            if (draw_action_button("##ModalLauncherBtn", tr(L, "Back to Launcher", "Kembali ke Launcher"),
                                   ImVec2(bw, kBtnHeight), true, g_ui.fonts.semibold, g_ui.anim_state)) {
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
        draw_raised_box(dl, ImVec2(x - 10, y - 5), ImVec2(x + sz.x + 10, y + sz.y + 5),
                        g_theme.card_bg, kRadiusSm, g_theme.card_rim, 1.0f);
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
    stop_pkg_poller();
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

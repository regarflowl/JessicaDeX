#include "keymap_loader.h"
#include "qt_key_map.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <json.hpp>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;
using nlohmann::json;

namespace dex_km {

fs::path path_from_utf8(const std::string &utf8) {
#ifdef _WIN32
    if (utf8.empty()) {
        return fs::path();
    }
    int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(),
                                   static_cast<int>(utf8.size()), nullptr, 0);
    if (wlen <= 0) {
        return fs::path();
    }
    std::wstring wstr(static_cast<size_t>(wlen), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(),
                        static_cast<int>(utf8.size()), wstr.data(), wlen);
    return fs::path(wstr);
#else
    return fs::path(utf8);
#endif
}

std::string path_to_utf8(const fs::path &p) {
#ifdef _WIN32
    std::wstring wstr = p.wstring();
    if (wstr.empty()) {
        return "";
    }
    int ulen = WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(),
                                   static_cast<int>(wstr.size()),
                                   nullptr, 0, nullptr, nullptr);
    if (ulen <= 0) {
        return "";
    }
    std::string out(static_cast<size_t>(ulen), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(),
                        static_cast<int>(wstr.size()),
                        out.data(), ulen, nullptr, nullptr);
    return out;
#else
    return p.string();
#endif
}

fs::path get_exe_dir_path() {
#ifdef _WIN32
    std::wstring buf(1024, L'\0');
    while (buf.size() <= 32768) {
        DWORD len = GetModuleFileNameW(nullptr, buf.data(),
                                       static_cast<DWORD>(buf.size()));
        if (len == 0) {
            return fs::path(L".");
        }
        if (len < buf.size()) {
            buf.resize(len);
            return fs::path(buf).parent_path();
        }
        buf.resize(buf.size() * 2);
    }
    return fs::path(L".");
#else
    std::string buf(1024, '\0');
    while (buf.size() <= 32768) {
        ssize_t len = readlink("/proc/self/exe", buf.data(), buf.size() - 1);
        if (len <= 0) {
            return fs::path(".");
        }
        if (static_cast<size_t>(len) < buf.size() - 1) {
            buf.resize(static_cast<size_t>(len));
            return fs::path(buf).parent_path();
        }
        buf.resize(buf.size() * 2);
    }
    return fs::path(".");
#endif
}

fs::path get_profiles_dir_path() {
    fs::path dir = get_exe_dir_path() / "profiles";
    std::error_code ec;
    if (!fs::exists(dir, ec)) {
        // Fallback when running from build dir (e.g., ./run x)
        fs::path dev_dir = fs::path("app/data/profiles");
        if (fs::exists(dev_dir, ec)) {
            return dev_dir;
        }
        fs::create_directories(dir, ec);
    }
    return dir;
}

fs::path get_config_file_path() {
    return get_exe_dir_path() / "config.json";
}

std::string get_exe_dir() {
    return path_to_utf8(get_exe_dir_path());
}

std::string get_profiles_dir() {
    return path_to_utf8(get_profiles_dir_path());
}

std::string get_config_path() {
    return path_to_utf8(get_config_file_path());
}

std::vector<std::string> list_profile_files() {
    std::vector<std::string> files;
    std::error_code ec;
    fs::path dir = get_profiles_dir_path();
    if (!fs::exists(dir, ec)) {
        return files;
    }
    for (const auto &entry : fs::directory_iterator(dir, ec)) {
        if (entry.is_regular_file() && entry.path().extension() == ".json") {
            files.push_back(path_to_utf8(entry.path()));
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

static NormPos read_pos(const json &j, float def_x = 0.5f, float def_y = 0.5f) {
    NormPos p{def_x, def_y};
    if (j.is_object()) {
        p.x = j.value("x", def_x);
        p.y = j.value("y", def_y);
    }
    return p;
}

static json write_pos(const NormPos &p) {
    return json{{"x", p.x}, {"y", p.y}};
}

bool load_profile(const std::string &path, KeyMapProfile &out) {
    fs::path fp = path_from_utf8(path);
    std::ifstream ifs(fp);
    if (!ifs.is_open()) {
        return false;
    }
    json j;
    try {
        ifs >> j;
    } catch (...) {
        return false;
    }

    out = KeyMapProfile{};
    out.file_path = path;
    out.name = path_to_utf8(fp.stem());
    out.package_name = j.value("packageName", "");
    out.switch_key = parse_qt_key(j.value("switchKey", "Key_QuoteLeft"));

    if (j.contains("mouseMoveMap") && j["mouseMoveMap"].is_object()) {
        const auto &mm = j["mouseMoveMap"];
        out.mouse_move_map.enabled = true;
        out.mouse_move_map.start_pos = read_pos(mm.value("startPos", json::object()), 0.57f, 0.5f);
        out.mouse_move_map.speed_ratio = mm.value("speedRatio", 1.0f);
        out.mouse_move_map.speed_ratio_x = mm.value("speedRatioX", out.mouse_move_map.speed_ratio);
        out.mouse_move_map.speed_ratio_y = mm.value("speedRatioY", out.mouse_move_map.speed_ratio);
        if (mm.contains("smallEyes") && mm["smallEyes"].is_object()) {
            const auto &se = mm["smallEyes"];
            out.mouse_move_map.small_eyes.enabled = true;
            out.mouse_move_map.small_eyes.key = parse_qt_key(se.value("key", "Key_Alt"));
            out.mouse_move_map.small_eyes.pos = read_pos(se.value("pos", json::object()), 0.8f, 0.3f);
        }
    }

    if (j.contains("keyMapNodes") && j["keyMapNodes"].is_array()) {
        for (const auto &jn : j["keyMapNodes"]) {
            if (!jn.is_object()) continue;
            std::string type_str = jn.value("type", "KMT_CLICK");
            KeyMapNode node;
            node.comment = jn.value("comment", "");

            if (type_str == "KMT_CLICK") {
                node.type = NodeType::Click;
                node.key = parse_qt_key(jn.value("key", ""));
                node.pos = read_pos(jn.value("pos", json::object()));
                node.switch_map = jn.value("switchMap", false);
                if (jn.contains("dragFire") && jn["dragFire"].is_boolean()) {
                    node.drag_fire = jn["dragFire"].get<bool>();
                    node.has_drag_fire = true;
                } else {
                    node.drag_fire = (node.key.mouse_button == SDL_BUTTON_LEFT &&
                                      node.pos.x >= 0.5f &&
                                      out.mouse_move_map.enabled);
                    node.has_drag_fire = false;
                }
            } else if (type_str == "KMT_CLICK_TWICE") {
                node.type = NodeType::ClickTwice;
                node.key = parse_qt_key(jn.value("key", ""));
                node.pos = read_pos(jn.value("pos", json::object()));
            } else if (type_str == "KMT_CLICK_MULTI") {
                node.type = NodeType::ClickMulti;
                node.key = parse_qt_key(jn.value("key", ""));
                if (jn.contains("clickNodes") && jn["clickNodes"].is_array()) {
                    for (const auto &cn : jn["clickNodes"]) {
                        ClickMultiItem item;
                        item.delay_ms = cn.value("delay", 0);
                        item.pos = read_pos(cn.value("pos", json::object()));
                        node.click_nodes.push_back(item);
                    }
                }
            } else if (type_str == "KMT_STEER_WHEEL") {
                node.type = NodeType::SteerWheel;
                node.center_pos = read_pos(jn.value("centerPos", json::object()), 0.16f, 0.75f);
                node.left_key = parse_qt_key(jn.value("leftKey", "Key_A"));
                node.right_key = parse_qt_key(jn.value("rightKey", "Key_D"));
                node.up_key = parse_qt_key(jn.value("upKey", "Key_W"));
                node.down_key = parse_qt_key(jn.value("downKey", "Key_S"));
                node.left_offset = jn.value("leftOffset", 0.1f);
                node.right_offset = jn.value("rightOffset", 0.1f);
                node.up_offset = jn.value("upOffset", 0.1f);
                node.down_offset = jn.value("downOffset", 0.1f);
            } else if (type_str == "KMT_DRAG") {
                node.type = NodeType::Drag;
                node.key = parse_qt_key(jn.value("key", ""));
                node.start_pos = read_pos(jn.value("startPos", json::object()), 0.4f, 0.5f);
                node.end_pos = read_pos(jn.value("endPos", json::object()), 0.6f, 0.5f);
                node.drag_speed = jn.value("dragSpeed", 1.0f);
            } else if (type_str == "KMT_MOBA_SKILL") {
                node.type = NodeType::MobaSkill;
                node.key = parse_qt_key(jn.value("key", ""));
                node.pos = read_pos(jn.value("pos", json::object()), 0.8f, 0.75f);
                node.skill_range = std::clamp(jn.value("range", 0.14f), 0.04f, 0.35f);
            } else {
                continue;
            }
            out.nodes.push_back(std::move(node));
        }
    }
    return true;
}

bool save_profile(const std::string &path, const KeyMapProfile &profile) {
    json j;
    j["switchKey"] = profile.switch_key.qt_name.empty() ? "Key_QuoteLeft" : profile.switch_key.qt_name;
    if (!profile.package_name.empty()) {
        j["packageName"] = profile.package_name;
    }

    if (profile.mouse_move_map.enabled) {
        json mm;
        mm["startPos"] = write_pos(profile.mouse_move_map.start_pos);
        mm["speedRatio"] = profile.mouse_move_map.speed_ratio;
        mm["speedRatioX"] = profile.mouse_move_map.speed_ratio_x;
        mm["speedRatioY"] = profile.mouse_move_map.speed_ratio_y;
        if (profile.mouse_move_map.small_eyes.enabled) {
            mm["smallEyes"] = {
                {"type", "KMT_CLICK"},
                {"key", profile.mouse_move_map.small_eyes.key.qt_name},
                {"pos", write_pos(profile.mouse_move_map.small_eyes.pos)},
            };
        }
        j["mouseMoveMap"] = mm;
    }

    json arr = json::array();
    for (const auto &n : profile.nodes) {
        json jn;
        if (!n.comment.empty()) {
            jn["comment"] = n.comment;
        }
        switch (n.type) {
            case NodeType::Click:
                jn["type"] = "KMT_CLICK";
                jn["key"] = n.key.qt_name;
                jn["pos"] = write_pos(n.pos);
                jn["switchMap"] = n.switch_map;
                if (n.has_drag_fire || n.drag_fire) {
                    jn["dragFire"] = n.drag_fire;
                }
                break;
            case NodeType::ClickTwice:
                jn["type"] = "KMT_CLICK_TWICE";
                jn["key"] = n.key.qt_name;
                jn["pos"] = write_pos(n.pos);
                break;
            case NodeType::ClickMulti: {
                jn["type"] = "KMT_CLICK_MULTI";
                jn["key"] = n.key.qt_name;
                json cn = json::array();
                for (const auto &item : n.click_nodes) {
                    cn.push_back({{"delay", item.delay_ms}, {"pos", write_pos(item.pos)}});
                }
                jn["clickNodes"] = cn;
                break;
            }
            case NodeType::SteerWheel:
                jn["type"] = "KMT_STEER_WHEEL";
                jn["centerPos"] = write_pos(n.center_pos);
                jn["leftKey"] = n.left_key.qt_name;
                jn["rightKey"] = n.right_key.qt_name;
                jn["upKey"] = n.up_key.qt_name;
                jn["downKey"] = n.down_key.qt_name;
                jn["leftOffset"] = n.left_offset;
                jn["rightOffset"] = n.right_offset;
                jn["upOffset"] = n.up_offset;
                jn["downOffset"] = n.down_offset;
                break;
            case NodeType::Drag:
                jn["type"] = "KMT_DRAG";
                jn["key"] = n.key.qt_name;
                jn["startPos"] = write_pos(n.start_pos);
                jn["endPos"] = write_pos(n.end_pos);
                jn["dragSpeed"] = n.drag_speed;
                break;
            case NodeType::MobaSkill:
                jn["type"] = "KMT_MOBA_SKILL";
                jn["key"] = n.key.qt_name;
                jn["pos"] = write_pos(n.pos);
                jn["range"] = n.skill_range;
                break;
        }
        arr.push_back(jn);
    }
    j["keyMapNodes"] = arr;

    fs::path fp = path_from_utf8(path);
    std::error_code ec;
    fs::create_directories(fp.parent_path(), ec);
    std::ofstream ofs(fp);
    if (!ofs.is_open()) {
        return false;
    }
    ofs << j.dump(2) << "\n";
    return ofs.good();
}

UiConfig load_ui_config() {
    UiConfig cfg;
    std::ifstream ifs(get_config_file_path());
    if (!ifs.is_open()) {
        return cfg;
    }
    try {
        json j;
        ifs >> j;
        cfg.show_overlay = j.value("show_overlay", true);
        cfg.overlay_opacity = j.value("overlay_opacity", 0.65f);
        cfg.active_profile = j.value("active_profile", "");
        cfg.show_crosshair = j.value("show_crosshair", false);
        cfg.crosshair_style = j.value("crosshair_style", 0);
        cfg.crosshair_size = j.value("crosshair_size", 12.0f);
        cfg.crosshair_color = j.value("crosshair_color", 0);
        cfg.launcher_mode = j.value("launcher_mode", 0);
        cfg.launcher_res_idx = j.value("launcher_res_idx", 0);
        cfg.launcher_fps_idx = j.value("launcher_fps_idx", 0);
        cfg.launcher_br_idx = j.value("launcher_br_idx", 0);
        cfg.launcher_gaming_res_idx = j.value("launcher_gaming_res_idx", 0);
        cfg.launcher_gaming_fps_idx = j.value("launcher_gaming_fps_idx", cfg.launcher_fps_idx);
        cfg.launcher_gaming_br_idx = j.value("launcher_gaming_br_idx", 1);
        cfg.launcher_gaming_custom_size = j.value("launcher_gaming_custom_size", "1600");
        cfg.launcher_audio = j.value("launcher_audio", true);
        cfg.launcher_screen_off = j.value("launcher_screen_off", true);
        cfg.launcher_dex_screen_mode = j.value("launcher_dex_screen_mode", cfg.launcher_screen_off ? 2 : 0);
        cfg.launcher_gaming_screen_mode = j.value("launcher_gaming_screen_mode", 0);
        cfg.launcher_custom_display = j.value("launcher_custom_display", "1920x1080/160");
        cfg.last_wifi_addr = j.value("last_wifi_addr", "");
        cfg.language = j.value("language", 0);
        cfg.light_theme = j.value("light_theme", false);
        cfg.accent_palette = j.value("accent_palette", 0);
    } catch (...) {
        // keep defaults
    }
    return cfg;
}

bool save_ui_config(const UiConfig &cfg) {
    json j = {
        {"show_overlay", cfg.show_overlay},
        {"overlay_opacity", cfg.overlay_opacity},
        {"active_profile", cfg.active_profile},
        {"show_crosshair", cfg.show_crosshair},
        {"crosshair_style", cfg.crosshair_style},
        {"crosshair_size", cfg.crosshair_size},
        {"crosshair_color", cfg.crosshair_color},
        {"launcher_mode", cfg.launcher_mode},
        {"launcher_res_idx", cfg.launcher_res_idx},
        {"launcher_fps_idx", cfg.launcher_fps_idx},
        {"launcher_br_idx", cfg.launcher_br_idx},
        {"launcher_gaming_res_idx", cfg.launcher_gaming_res_idx},
        {"launcher_gaming_fps_idx", cfg.launcher_gaming_fps_idx},
        {"launcher_gaming_br_idx", cfg.launcher_gaming_br_idx},
        {"launcher_gaming_custom_size", cfg.launcher_gaming_custom_size},
        {"launcher_audio", cfg.launcher_audio},
        {"launcher_screen_off", cfg.launcher_dex_screen_mode == 2},
        {"launcher_dex_screen_mode", cfg.launcher_dex_screen_mode},
        {"launcher_gaming_screen_mode", cfg.launcher_gaming_screen_mode},
        {"launcher_custom_display", cfg.launcher_custom_display},
        {"last_wifi_addr", cfg.last_wifi_addr},
        {"language", cfg.language},
        {"light_theme", cfg.light_theme},
        {"accent_palette", cfg.accent_palette},
    };
    std::ofstream ofs(get_config_file_path());
    if (!ofs.is_open()) {
        return false;
    }
    ofs << j.dump(2) << "\n";
    return ofs.good();
}

} // namespace dex_km

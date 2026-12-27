#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#endif

#include "dex_ui/adb_probe.h"
#include "dex_ui/keymapper/keymap_loader.h"
#include "dex_ui/keymapper/keymapper_c.h"
#include "dex_ui/keymapper/keymapper_engine.h"
#include "dex_ui/keymapper/qt_key_map.h"

extern "C" {
#include "control_msg.h"
#include "options.h"
#include "util/log.h"
}

namespace fs = std::filesystem;

static std::vector<sc_control_msg> g_msgs;
static struct sc_controller *const kFakeCtrl = reinterpret_cast<struct sc_controller *>(0x1);

extern "C" bool sc_controller_push_msg(struct sc_controller *controller,
                                       const struct sc_control_msg *msg) {
    (void) controller;
    if (msg) g_msgs.push_back(*msg);
    return true;
}

static void test_adb_validators() {
    assert(dex_ui::is_valid_wifi_addr("192.168.1.5:5555"));
    assert(dex_ui::is_valid_wifi_addr("phone.local:40123"));
    assert(dex_ui::is_valid_wifi_addr("10.0.0.2"));
    assert(!dex_ui::is_valid_wifi_addr("192.168.1.5:5555;id"));
    assert(!dex_ui::is_valid_wifi_addr("192.168.1.5 && calc"));
    assert(!dex_ui::is_valid_wifi_addr("-s"));
    assert(!dex_ui::is_valid_wifi_addr("192.168.1.5:99999"));
    assert(!dex_ui::is_valid_wifi_addr("192.168.1.5:0"));
    assert(!dex_ui::is_valid_wifi_addr(":5555"));
    assert(!dex_ui::is_valid_wifi_addr("192.168.1.5:"));

    assert(dex_ui::is_valid_serial("RR8X1023N7H"));
    assert(dex_ui::is_valid_serial("192.168.1.5:5555"));
    assert(!dex_ui::is_valid_serial("-d"));
    assert(!dex_ui::is_valid_serial("abc;id"));
    assert(!dex_ui::is_valid_serial("abc def"));

    assert(dex_ui::is_valid_pair_code("123456"));
    assert(dex_ui::is_valid_pair_code("000000"));
    assert(!dex_ui::is_valid_pair_code("12345"));
    assert(!dex_ui::is_valid_pair_code("1234567"));
    assert(!dex_ui::is_valid_pair_code("12345a"));
    assert(!dex_ui::is_valid_pair_code(""));

    assert(dex_ui::is_wifi_serial("192.168.1.5:5555"));
    assert(dex_ui::is_wifi_serial("adb-RR8X1023N7H-aBc123._adb-tls-connect._tcp"));
    assert(dex_ui::is_wifi_serial("adb-RR8X1023N7H-aBc123._adb._tcp"));
    assert(!dex_ui::is_wifi_serial("RR8X1023N7H"));
    assert(!dex_ui::is_wifi_serial("emulator-5554"));

    assert(dex_ui::parse_foreground_package(
               "  mCurrentFocus=Window{abc u0 com.mobile.legends/com.moba.unityplugin.MobaGameUnityActivity}") ==
           "com.mobile.legends");
    assert(dex_ui::parse_foreground_package(
               "  topResumedActivity=ActivityRecord{123 u0 com.tencent.ig/com.epicgames.ue4.SplashActivity t9}") ==
           "com.tencent.ig");
    assert(dex_ui::parse_foreground_package("mCurrentFocus=null").empty());
}

static void test_qt_key_map_and_utf8_loader() {
    auto k_num0 = dex_km::parse_qt_key("Key_Num0");
    auto k_nument = dex_km::parse_qt_key("Key_NumEnter");
    auto k_ins = dex_km::parse_qt_key("Key_Insert");
    assert(k_num0.keycode == SDLK_KP_0 && dex_km::sdl_key_to_qt(SDLK_KP_0) == "Key_Num0");
    assert(k_nument.keycode == SDLK_KP_ENTER);
    assert(k_ins.keycode == SDLK_INSERT);
    assert(dex_km::scancode_to_us_keycode(SDL_SCANCODE_W) == SDLK_W);

    fs::path tmp_dir = fs::temp_directory_path() / dex_km::path_from_utf8("scrcpy_km_test_日本語_é");
    std::error_code ec;
    fs::remove_all(tmp_dir, ec);
    std::string ppath = dex_km::path_to_utf8(tmp_dir / dex_km::path_from_utf8("profil_テスト.json"));

    dex_km::KeyMapProfile p;
    p.name = "profil_テスト";
    p.package_name = "com.mobile.legends";
    p.switch_key = dex_km::parse_qt_key("Key_QuoteLeft");
    p.mouse_move_map.enabled = true;
    dex_km::KeyMapNode n;
    n.type = dex_km::NodeType::Click;
    n.key = dex_km::parse_qt_key("LeftButton");
    n.pos = {0.85f, 0.75f};
    n.drag_fire = false;
    n.has_drag_fire = true;
    p.nodes.push_back(n);

    dex_km::KeyMapNode moba_n;
    moba_n.type = dex_km::NodeType::MobaSkill;
    moba_n.key = dex_km::parse_qt_key("Key_Q");
    moba_n.pos = {0.75f, 0.78f};
    moba_n.skill_range = 0.16f;
    p.nodes.push_back(moba_n);

    assert(dex_km::save_profile(ppath, p));
    dex_km::KeyMapProfile loaded;
    assert(dex_km::load_profile(ppath, loaded));
    assert(loaded.name == p.name);
    assert(loaded.package_name == "com.mobile.legends");
    assert(loaded.nodes.size() == 2);
    assert(loaded.nodes[0].has_drag_fire && !loaded.nodes[0].drag_fire);
    assert(loaded.nodes[1].type == dex_km::NodeType::MobaSkill);
    assert(std::fabs(loaded.nodes[1].skill_range - 0.16f) < 0.001f);
    fs::remove_all(tmp_dir, ec);
}

static void test_keymapper_engine_state_machine() {
    auto &km = dex_km::KeymapperEngine::instance();
    km.init(nullptr, kFakeCtrl);
    km.set_frame_size({1000, 500});
    sc_keymapper_set_orientation(SC_ORIENTATION_0);

    dex_km::KeyMapProfile p;
    p.name = "engine_test";
    p.switch_key = dex_km::parse_qt_key("Key_QuoteLeft");
    p.mouse_move_map.enabled = true;
    p.mouse_move_map.start_pos = {0.5f, 0.5f};

    dex_km::KeyMapNode click_n;
    click_n.type = dex_km::NodeType::Click;
    click_n.key = dex_km::parse_qt_key("Key_F");
    click_n.pos = {0.2f, 0.8f};
    p.nodes.push_back(click_n);

    dex_km::KeyMapNode twice_n;
    twice_n.type = dex_km::NodeType::ClickTwice;
    twice_n.key = dex_km::parse_qt_key("RightButton");
    twice_n.pos = {0.8f, 0.5f};
    p.nodes.push_back(twice_n);

    dex_km::KeyMapNode sw_n;
    sw_n.type = dex_km::NodeType::SteerWheel;
    sw_n.center_pos = {0.2f, 0.7f};
    sw_n.up_key = dex_km::parse_qt_key("Key_W");
    sw_n.down_key = dex_km::parse_qt_key("Key_S");
    sw_n.left_key = dex_km::parse_qt_key("Key_A");
    sw_n.right_key = dex_km::parse_qt_key("Key_D");
    p.nodes.push_back(sw_n);

    km.set_profile(p);
    km.set_enabled(true);

    // Orientation 90 transform
    sc_keymapper_set_orientation(SC_ORIENTATION_90);
    g_msgs.clear();
    SDL_Event ev{};
    ev.type = SDL_EVENT_KEY_DOWN;
    ev.key.key = SDLK_F;
    assert(km.process_event(ev));
    assert(g_msgs.size() == 1);
    assert(std::abs(g_msgs[0].inject_touch_event.position.point.x - 799) <= 1);
    assert(std::abs(g_msgs[0].inject_touch_event.position.point.y - 399) <= 1);
    sc_keymapper_set_orientation(SC_ORIENTATION_0);

    // Chat pause F1 releases held input and passes keys through
    g_msgs.clear();
    assert(km.process_event(ev));
    SDL_Event f1{};
    f1.type = SDL_EVENT_KEY_DOWN;
    f1.key.key = SDLK_F1;
    assert(km.process_event(f1));
    assert(km.user_paused());
    assert(g_msgs.back().inject_touch_event.action == AMOTION_EVENT_ACTION_UP);
    assert(!km.process_event(ev)); // F passes through while paused
    assert(km.process_event(f1));  // resume
    assert(!km.user_paused());

    // Non-Latin Cyrillic keycode on physical W key triggers SteerWheel
    g_msgs.clear();
    SDL_Event cyr{};
    cyr.type = SDL_EVENT_KEY_DOWN;
    cyr.key.key = 0x0446;
    cyr.key.scancode = SDL_SCANCODE_W;
    assert(km.process_event(cyr));
    assert(g_msgs.size() == 2);
    cyr.type = SDL_EVENT_KEY_UP;
    assert(km.process_event(cyr));

    // Aim lock + fast tick + Alt shortcut block + ClickTwice >=25ms pulse
    assert(!sc_keymapper_needs_fast_tick());
    km.set_mouse_locked(true);
    assert(sc_keymapper_needs_fast_tick());
    SDL_Event altf{};
    altf.type = SDL_EVENT_KEY_DOWN;
    altf.key.key = SDLK_O;
    altf.key.mod = SDL_KMOD_LALT;
    assert(km.process_event(altf));

    g_msgs.clear();
    SDL_Event rmb{};
    rmb.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    rmb.button.button = SDL_BUTTON_RIGHT;
    assert(km.process_event(rmb));
    assert(g_msgs.size() == 1 && g_msgs[0].inject_touch_event.action == AMOTION_EVENT_ACTION_DOWN);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    km.tick();
    assert(g_msgs.size() == 2 && g_msgs[1].inject_touch_event.action == AMOTION_EVENT_ACTION_UP);

    // Disconnect release_all unlocks mouse
    sc_keymapper_release_all();
    assert(!km.mouse_locked());

    // ClickMulti sequential relative delays + Drag interpolation + MobaSkill directional aim
    dex_km::KeyMapProfile p2;
    p2.name = "advanced_nodes";
    p2.switch_key = dex_km::parse_qt_key("Key_QuoteLeft");

    dex_km::KeyMapNode multi_n;
    multi_n.type = dex_km::NodeType::ClickMulti;
    multi_n.key = dex_km::parse_qt_key("Key_M");
    multi_n.click_nodes = {
        {0, {0.2f, 0.2f}},
        {35, {0.4f, 0.4f}},
    };
    p2.nodes.push_back(multi_n);

    dex_km::KeyMapNode drag_n;
    drag_n.type = dex_km::NodeType::Drag;
    drag_n.key = dex_km::parse_qt_key("Key_G");
    drag_n.start_pos = {0.2f, 0.5f};
    drag_n.end_pos = {0.8f, 0.5f};
    drag_n.drag_speed = 2.0f;
    p2.nodes.push_back(drag_n);

    dex_km::KeyMapNode moba_n;
    moba_n.type = dex_km::NodeType::MobaSkill;
    moba_n.key = dex_km::parse_qt_key("Key_Q");
    moba_n.pos = {0.8f, 0.8f};
    moba_n.skill_range = 0.15f;
    p2.nodes.push_back(moba_n);

    km.set_profile(p2);
    km.set_video_rect({0.0f, 0.0f, 1000.0f, 500.0f});

    // ClickMulti: step 0 DOWN -> 25ms UP -> +35ms step 1 DOWN -> 25ms UP
    g_msgs.clear();
    SDL_Event mkey{};
    mkey.type = SDL_EVENT_KEY_DOWN;
    mkey.key.key = SDLK_M;
    assert(km.process_event(mkey));
    km.tick();
    assert(g_msgs.size() == 1 && g_msgs[0].inject_touch_event.action == AMOTION_EVENT_ACTION_DOWN);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    km.tick();
    assert(g_msgs.size() == 2 && g_msgs[1].inject_touch_event.action == AMOTION_EVENT_ACTION_UP);
    std::this_thread::sleep_for(std::chrono::milliseconds(45));
    km.tick();
    assert(g_msgs.size() == 3 && g_msgs[2].inject_touch_event.action == AMOTION_EVENT_ACTION_DOWN);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    km.tick();
    assert(g_msgs.size() == 4 && g_msgs[3].inject_touch_event.action == AMOTION_EVENT_ACTION_UP);

    // Drag: DOWN -> MOVE(s) -> UP
    g_msgs.clear();
    SDL_Event gkey{};
    gkey.type = SDL_EVENT_KEY_DOWN;
    gkey.key.key = SDLK_G;
    assert(km.process_event(gkey));
    assert(!g_msgs.empty() && g_msgs[0].inject_touch_event.action == AMOTION_EVENT_ACTION_DOWN);
    for (int i = 0; i < 6; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
        km.tick();
    }
    assert(g_msgs.size() >= 3);
    assert(g_msgs.back().inject_touch_event.action == AMOTION_EVENT_ACTION_UP);

    // MobaSkill: cursor at right side of center (0.9, 0.5) -> Q DOWN + MOVE right of skill pos -> Q UP
    g_msgs.clear();
    SDL_Event mm{};
    mm.type = SDL_EVENT_MOUSE_MOTION;
    mm.motion.x = 900.0f;
    mm.motion.y = 250.0f;
    km.process_event(mm);
    SDL_Event qkey{};
    qkey.type = SDL_EVENT_KEY_DOWN;
    qkey.key.key = SDLK_Q;
    assert(km.process_event(qkey));
    assert(g_msgs.size() == 2);
    assert(g_msgs[0].inject_touch_event.action == AMOTION_EVENT_ACTION_DOWN);
    assert(g_msgs[1].inject_touch_event.action == AMOTION_EVENT_ACTION_MOVE);
    assert(g_msgs[1].inject_touch_event.position.point.x > g_msgs[0].inject_touch_event.position.point.x);
    qkey.type = SDL_EVENT_KEY_UP;
    assert(km.process_event(qkey));
    assert(g_msgs.back().inject_touch_event.action == AMOTION_EVENT_ACTION_UP);

    // Physical Gamepad: Left Stick -> SteerWheel analog touch + Right Trigger -> LeftButton fire
    dex_km::KeyMapProfile p3;
    p3.name = "gamepad_test";
    p3.switch_key = dex_km::parse_qt_key("Key_QuoteLeft");
    dex_km::KeyMapNode gsw;
    gsw.type = dex_km::NodeType::SteerWheel;
    gsw.center_pos = {0.2f, 0.7f};
    gsw.right_offset = 0.1f;
    p3.nodes.push_back(gsw);
    dex_km::KeyMapNode gfire;
    gfire.type = dex_km::NodeType::Click;
    gfire.key = dex_km::parse_qt_key("LeftButton");
    gfire.pos = {0.85f, 0.75f};
    p3.nodes.push_back(gfire);
    km.set_profile(p3);

    g_msgs.clear();
    SDL_Event gp_ax{};
    gp_ax.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    gp_ax.gaxis.axis = SDL_GAMEPAD_AXIS_LEFTX;
    gp_ax.gaxis.value = 32767;
    assert(km.process_event(gp_ax));
    assert(g_msgs.size() == 2);
    assert(g_msgs[0].inject_touch_event.action == AMOTION_EVENT_ACTION_DOWN);
    assert(g_msgs[1].inject_touch_event.action == AMOTION_EVENT_ACTION_MOVE);
    assert(g_msgs[1].inject_touch_event.position.point.x > g_msgs[0].inject_touch_event.position.point.x);
    gp_ax.gaxis.value = 0;
    assert(km.process_event(gp_ax));
    assert(g_msgs.back().inject_touch_event.action == AMOTION_EVENT_ACTION_UP);

    g_msgs.clear();
    gp_ax.gaxis.axis = SDL_GAMEPAD_AXIS_RIGHT_TRIGGER;
    gp_ax.gaxis.value = 30000;
    assert(km.process_event(gp_ax));
    assert(g_msgs.size() == 1 && g_msgs[0].inject_touch_event.action == AMOTION_EVENT_ACTION_DOWN);
    gp_ax.gaxis.value = 0;
    assert(km.process_event(gp_ax));
    assert(g_msgs.size() == 2 && g_msgs[1].inject_touch_event.action == AMOTION_EVENT_ACTION_UP);

    km.destroy();
}

static void test_log_file_and_last_error() {
    fs::path log_path = fs::temp_directory_path() / "scrcpy_test_log.txt";
    std::error_code ec;
    fs::remove(log_path, ec);

    sc_log_configure();
    sc_log_set_file(log_path.string().c_str());
    LOGE("Simulated test error %d", 42);
    char buf[128] = {};
    assert(sc_log_copy_last_error(buf, sizeof(buf)));
    assert(std::strstr(buf, "Simulated test error 42") != nullptr);
    sc_log_close_file();

    std::ifstream ifs(log_path);
    std::string contents((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    assert(contents.find("Simulated test error 42") != std::string::npos);
    fs::remove(log_path, ec);
}

static void test_adb_timeout_kill() {
#ifndef _WIN32
    fs::path shim_dir = fs::temp_directory_path() / "scrcpy_adb_timeout_shim";
    std::error_code ec;
    fs::create_directories(shim_dir, ec);
    fs::path shim = shim_dir / "adb";
    {
        std::ofstream ofs(shim);
        ofs << "#!/bin/sh\nsleep 30\n";
    }
    chmod(shim.c_str(), 0755);

    const char *old_path_c = std::getenv("PATH");
    std::string old_path = old_path_c ? old_path_c : "";
    std::string new_path = shim_dir.string() + ":" + old_path;
    setenv("PATH", new_path.c_str(), 1);

    auto t0 = std::chrono::steady_clock::now();
    std::string out = dex_ui::run_adb_argv({"hang"}, 250);
    auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();

    setenv("PATH", old_path.c_str(), 1);
    fs::remove_all(shim_dir, ec);

    (void) out;
    assert(elapsed_ms < 1500);
#endif
}

int main() {
    test_adb_validators();
    test_qt_key_map_and_utf8_loader();
    test_keymapper_engine_state_machine();
    test_log_file_and_last_error();
    test_adb_timeout_kill();
    return 0;
}

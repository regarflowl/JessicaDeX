#include <cassert>
#include <cmath>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include "dex_ui/adb_probe.h"
#include "dex_ui/keymapper/keymap_loader.h"
#include "dex_ui/keymapper/keymapper_c.h"
#include "dex_ui/keymapper/keymapper_engine.h"
#include "dex_ui/keymapper/qt_key_map.h"

extern "C" {
#include "control_msg.h"
#include "options.h"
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
    p.switch_key = dex_km::parse_qt_key("Key_QuoteLeft");
    p.mouse_move_map.enabled = true;
    dex_km::KeyMapNode n;
    n.type = dex_km::NodeType::Click;
    n.key = dex_km::parse_qt_key("LeftButton");
    n.pos = {0.85f, 0.75f};
    n.drag_fire = false;
    n.has_drag_fire = true;
    p.nodes.push_back(n);

    assert(dex_km::save_profile(ppath, p));
    dex_km::KeyMapProfile loaded;
    assert(dex_km::load_profile(ppath, loaded));
    assert(loaded.name == p.name);
    assert(loaded.nodes.size() == 1);
    assert(loaded.nodes[0].has_drag_fire && !loaded.nodes[0].drag_fire);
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
    km.destroy();
}

int main() {
    test_adb_validators();
    test_qt_key_map_and_utf8_loader();
    test_keymapper_engine_state_machine();
    return 0;
}

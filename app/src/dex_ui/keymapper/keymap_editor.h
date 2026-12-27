#ifndef SCRCPY_DEX_KEYMAP_EDITOR_H
#define SCRCPY_DEX_KEYMAP_EDITOR_H

#include "keymap_types.h"
#include <SDL3/SDL.h>
#include <functional>
#include <string>

namespace dex_km {

class KeymapEditor {
public:
    bool is_open() const { return open_; }

    void open(const KeyMapProfile &profile);
    void close();

    // Captures key/mouse rebinding or Delete key while editor is open
    bool process_event(const SDL_Event &event);

    // Renders dimmed interactive canvas + right-side editor palette
    void render(const SDL_FRect &video_rect,
                float sidebar_width,
                UiConfig &ui_cfg,
                const std::function<void(const KeyMapProfile &)> &on_saved,
                const std::function<void(const std::string &)> &on_deleted = nullptr);

private:
    enum class DragTarget {
        None,
        NodePos,
        DragEnd,
        SteerRadius,
        MouseLookPos,
        SmallEyesPos,
        ClickMultiSub,
    };

    enum class RebindTarget {
        None,
        NodeKey,
        SwitchKey,
        SmallEyesKey,
        SteerUp,
        SteerDown,
        SteerLeft,
        SteerRight,
    };

    void apply_rebind(const KeyBinding &b);

    bool open_ = false;
    KeyMapProfile draft_;
    char name_buf_[128] = {};
    char pkg_buf_[128] = {};
    std::string status_msg_;

    int selected_node_ = -1;    // -1 = none, -2 = mouseMoveMap, -3 = smallEyes
    int selected_sub_idx_ = -1; // sub-node index for ClickMulti
    DragTarget drag_target_ = DragTarget::None;
    RebindTarget rebind_target_ = RebindTarget::None;
    bool confirm_delete_ = false;

    // Macro Recorder (ClickMulti)
    bool recording_macro_ = false;
    uint64_t macro_last_ms_ = 0;
    std::vector<ClickMultiItem> macro_steps_;
};

} // namespace dex_km

#endif

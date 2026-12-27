#ifndef SCRCPY_DEX_TOUCH_POOL_H
#define SCRCPY_DEX_TOUCH_POOL_H

#include <cstdint>

extern "C" {
#include "android/input.h"
#include "coords.h"
#include "options.h"
struct sc_controller;
struct sc_control_msg;
bool sc_controller_push_msg(struct sc_controller *controller,
                            const struct sc_control_msg *msg);
}

namespace dex_km {

class TouchPool {
public:
    static constexpr int kMaxFingers = 10;
    static constexpr uint64_t kBasePointerId = 0x1000;

    TouchPool() { reset(); }

    void reset();
    uint64_t alloc();
    uint64_t alloc_different(uint64_t avoid_pid);
    void release(uint64_t pointer_id);
    bool is_active(uint64_t pointer_id) const;

    void send_touch(struct sc_controller *ctrl,
                    enum android_motionevent_action action,
                    uint64_t pointer_id,
                    float norm_x, float norm_y,
                    struct sc_size frame_size,
                    float pressure,
                    enum sc_orientation orientation = SC_ORIENTATION_0);

    void release_all(struct sc_controller *ctrl,
                     struct sc_size frame_size,
                     enum sc_orientation orientation = SC_ORIENTATION_0);

private:
    struct Slot {
        bool used = false;
        float last_x = 0.5f;
        float last_y = 0.5f;
    };
    Slot slots_[kMaxFingers];
};

} // namespace dex_km

#endif

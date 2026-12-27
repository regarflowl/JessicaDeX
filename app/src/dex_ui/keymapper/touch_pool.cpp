#include "touch_pool.h"

#include <algorithm>
#include <cstring>

extern "C" {
#include "control_msg.h"
}

namespace dex_km {

void TouchPool::reset() {
    for (int i = 0; i < kMaxFingers; ++i) {
        slots_[i] = Slot{};
    }
}

uint64_t TouchPool::alloc() {
    for (int i = 0; i < kMaxFingers; ++i) {
        if (!slots_[i].used) {
            slots_[i].used = true;
            return kBasePointerId + static_cast<uint64_t>(i);
        }
    }
    return 0;
}

uint64_t TouchPool::alloc_different(uint64_t avoid_pid) {
    for (int i = 0; i < kMaxFingers; ++i) {
        uint64_t pid = kBasePointerId + static_cast<uint64_t>(i);
        if (!slots_[i].used && pid != avoid_pid) {
            slots_[i].used = true;
            return pid;
        }
    }
    return alloc();
}

void TouchPool::release(uint64_t pointer_id) {
    if (pointer_id < kBasePointerId) return;
    uint64_t idx = pointer_id - kBasePointerId;
    if (idx < kMaxFingers) {
        slots_[idx].used = false;
    }
}

bool TouchPool::is_active(uint64_t pointer_id) const {
    if (pointer_id < kBasePointerId) return false;
    uint64_t idx = pointer_id - kBasePointerId;
    return idx < kMaxFingers && slots_[idx].used;
}

static void transform_norm_for_orientation(float nx, float ny,
                                           enum sc_orientation orientation,
                                           float &out_fx, float &out_fy) {
    switch (orientation) {
        case SC_ORIENTATION_0:
            out_fx = nx;
            out_fy = ny;
            break;
        case SC_ORIENTATION_90:
            out_fx = ny;
            out_fy = 1.0f - nx;
            break;
        case SC_ORIENTATION_180:
            out_fx = 1.0f - nx;
            out_fy = 1.0f - ny;
            break;
        case SC_ORIENTATION_270:
            out_fx = 1.0f - ny;
            out_fy = nx;
            break;
        case SC_ORIENTATION_FLIP_0:
            out_fx = 1.0f - nx;
            out_fy = ny;
            break;
        case SC_ORIENTATION_FLIP_90:
            out_fx = 1.0f - ny;
            out_fy = 1.0f - nx;
            break;
        case SC_ORIENTATION_FLIP_180:
            out_fx = nx;
            out_fy = 1.0f - ny;
            break;
        case SC_ORIENTATION_FLIP_270:
        default:
            out_fx = ny;
            out_fy = nx;
            break;
    }
}

void TouchPool::send_touch(struct sc_controller *ctrl,
                           enum android_motionevent_action action,
                           uint64_t pointer_id,
                           float norm_x, float norm_y,
                           struct sc_size frame_size,
                           float pressure,
                           enum sc_orientation orientation) {
    if (!ctrl || pointer_id == 0 || frame_size.width == 0 || frame_size.height == 0) {
        return;
    }
    norm_x = std::clamp(norm_x, 0.0f, 1.0f);
    norm_y = std::clamp(norm_y, 0.0f, 1.0f);

    if (pointer_id >= kBasePointerId && (pointer_id - kBasePointerId) < kMaxFingers) {
        auto &slot = slots_[pointer_id - kBasePointerId];
        slot.last_x = norm_x;
        slot.last_y = norm_y;
    }

    float fx = norm_x;
    float fy = norm_y;
    transform_norm_for_orientation(norm_x, norm_y, orientation, fx, fy);

    struct sc_control_msg msg;
    std::memset(&msg, 0, sizeof(msg));
    msg.type = SC_CONTROL_MSG_TYPE_INJECT_TOUCH_EVENT;
    msg.inject_touch_event.action = action;
    msg.inject_touch_event.action_button = static_cast<enum android_motionevent_buttons>(0);
    msg.inject_touch_event.buttons = static_cast<enum android_motionevent_buttons>(0);
    msg.inject_touch_event.pointer_id = pointer_id;
    msg.inject_touch_event.position.screen_size = frame_size;
    msg.inject_touch_event.position.point.x =
        static_cast<int32_t>(fx * static_cast<float>(frame_size.width - 1));
    msg.inject_touch_event.position.point.y =
        static_cast<int32_t>(fy * static_cast<float>(frame_size.height - 1));
    msg.inject_touch_event.pressure = pressure;

    sc_controller_push_msg(ctrl, &msg);
}

void TouchPool::release_all(struct sc_controller *ctrl,
                            struct sc_size frame_size,
                            enum sc_orientation orientation) {
    for (int i = 0; i < kMaxFingers; ++i) {
        if (slots_[i].used) {
            uint64_t pid = kBasePointerId + static_cast<uint64_t>(i);
            send_touch(ctrl, AMOTION_EVENT_ACTION_UP, pid,
                       slots_[i].last_x, slots_[i].last_y, frame_size, 0.0f, orientation);
            slots_[i].used = false;
        }
    }
}

} // namespace dex_km

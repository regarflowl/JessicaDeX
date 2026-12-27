#ifndef SCRCPY_DEX_KEYMAPPER_C_H
#define SCRCPY_DEX_KEYMAPPER_C_H

#include <stdbool.h>
#include <SDL3/SDL.h>

#include "coords.h"
#include "options.h"

struct sc_controller;

#ifdef __cplusplus
extern "C" {
#endif

void sc_keymapper_init(SDL_Window *window, struct sc_controller *controller);
void sc_keymapper_set_frame_size(struct sc_size frame_size);
void sc_keymapper_set_orientation(enum sc_orientation orientation);
void sc_keymapper_set_video_rect(const SDL_FRect *video_rect);
bool sc_keymapper_process_event(const SDL_Event *event);
void sc_keymapper_tick(void);
bool sc_keymapper_needs_fast_tick(void);
void sc_keymapper_release_all(void);
void sc_keymapper_destroy(void);

#ifdef __cplusplus
}
#endif

#endif

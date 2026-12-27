#ifndef SCRCPY_DEX_UI_H
#define SCRCPY_DEX_UI_H

#include <stdbool.h>
#include <stddef.h>
#include <SDL3/SDL.h>

#include "coords.h"
#include "options.h"

struct sc_controller;

#ifdef __cplusplus
extern "C" {
#endif

// Runs the standalone Startup Launcher window.
// Returns true if the user clicked Launch (populating *opts), false if cancelled.
bool sc_ui_run_launcher(struct scrcpy_options *opts);

// Initializes Dear ImGui inside the active scrcpy SDL3 window/renderer.
bool sc_ui_init(SDL_Window *window, SDL_Renderer *renderer,
                struct sc_controller *controller,
                const struct scrcpy_options *opts);

// Forwards an SDL_Event to ImGui / KeymapEditor.
// Returns true if the UI consumed the event (must not be forwarded to Android).
bool sc_ui_process_event(const SDL_Event *event);

// Renders sidebar, popovers, keymap HUD overlay, and keymap editor.
void sc_ui_render(const SDL_FRect *video_rect, struct sc_size frame_size, float fps);

// Shuts down Dear ImGui cleanly before destroying SDL_Renderer/SDL_Window.
void sc_ui_destroy(void);

// Width in pixels reserved on the right side of the window for the sidebar.
int sc_ui_get_sidebar_width(void);

// Returns true once whenever sidebar width changes so screen.c recomputes video rect.
bool sc_ui_consume_layout_dirty(void);

// Returns true once when the user clicked the Fullscreen button in the sidebar.
bool sc_ui_consume_fullscreen_toggle(void);

// Returns true if UI or keymapper needs periodic redraws even without new video frames.
bool sc_ui_needs_redraw(void);

// Writes UTF-8 path to jessicadex.log next to the executable into buf.
bool sc_ui_get_log_path(char *buf, size_t size);

// Keeps sidebar Power button state in sync with keyboard shortcuts (Alt+O / Alt+Shift+O).
void sc_ui_notify_display_power(bool on);

// Returns true once if the user requested returning to the Startup Launcher from a session.
bool sc_ui_consume_return_to_launcher(void);

#ifdef __cplusplus
}
#endif

#endif

#ifndef HWOW_WINDOWS_BRIDGE_H
#define HWOW_WINDOWS_BRIDGE_H
#include <stdint.h>
#include "../engine.h"

#ifdef __cplusplus
extern "C" {
#endif

/* POD-only ABI between Swift and the Win32 implementation. Keep SDK handles
 * out of this header so Swift's Clang importer never parses Windows.h. */
extern intptr_t hwow_swift_window_proc(uintptr_t window, uint32_t message,
                                      uintptr_t wparam, intptr_t lparam);
/* Observational map lookup on the serial engine queue. Status 1 means *map_id
 * is valid, including map 0. Does not grant or invalidate a teleport token. */
int32_t hw_windows_current_map(HWEngine *engine, uint32_t *map_id);
int32_t hw_ui_dpi(uintptr_t window);
uintptr_t hw_ui_make_window(const uint16_t *title, int32_t width, int32_t height);
uintptr_t hw_ui_make_editor(uintptr_t owner, const uint16_t *title, int32_t width, int32_t height);
void hw_ui_activate(uintptr_t window);
void hw_ui_focus(uintptr_t handle);
int32_t hw_ui_confirm(uintptr_t owner, const uint16_t *title, const uint16_t *message);
uintptr_t hw_ui_control(uintptr_t parent, int32_t identifier, int32_t kind, const uint16_t *text);
void hw_ui_move(uintptr_t handle, int32_t x, int32_t y, int32_t w, int32_t h);
int32_t hw_ui_client_width(uintptr_t window);
int32_t hw_ui_client_height(uintptr_t window);
void hw_ui_minimum_size(uintptr_t window, intptr_t data, int32_t w, int32_t h);
void hw_ui_text(uintptr_t handle, const uint16_t *text);
int32_t hw_ui_get_text(uintptr_t handle, uint16_t *text, int32_t capacity);
int32_t hw_ui_text_length(uintptr_t handle);
void hw_ui_limit_text(uintptr_t handle, int32_t maximum);
void hw_ui_enable(uintptr_t handle, int32_t enabled);
int32_t hw_ui_enabled(uintptr_t handle);
void hw_ui_check(uintptr_t handle, int32_t checked);
int32_t hw_ui_checked(uintptr_t handle);
void hw_ui_combo_reset(uintptr_t handle);
void hw_ui_combo_add(uintptr_t handle, const uint16_t *text);
void hw_ui_combo_select(uintptr_t handle, int32_t index);
int32_t hw_ui_combo_index(uintptr_t handle);
void hw_ui_list_reset(uintptr_t handle);
void hw_ui_list_add(uintptr_t handle, const uint16_t *text);
void hw_ui_list_select(uintptr_t handle, int32_t index);
int32_t hw_ui_list_index(uintptr_t handle);
void hw_ui_slider_range(uintptr_t handle, int32_t minimum, int32_t maximum);
void hw_ui_slider_position(uintptr_t handle, int32_t position);
int32_t hw_ui_slider_value(uintptr_t handle);
uintptr_t hw_ui_font(uintptr_t window, int32_t points, int32_t bold);
void hw_ui_set_font(uintptr_t handle, uintptr_t font);
void hw_ui_delete_font(uintptr_t font);
intptr_t hw_ui_control_colour(uintptr_t dc, intptr_t control, int32_t accent);
int32_t hw_ui_control_id(intptr_t handle);
void hw_ui_show(uintptr_t window);
void hw_ui_destroy(uintptr_t window);
void hw_ui_timer(uintptr_t window);
void hw_ui_stop_timer(uintptr_t window);
void hw_ui_post(uintptr_t window, uint32_t message);
void hw_ui_quit(void);
intptr_t hw_ui_default(uintptr_t window, uint32_t message, uintptr_t wp, intptr_t lp);
int32_t hw_ui_loop(uintptr_t window);
void hw_ui_exit(int32_t status);
void hw_ui_smoke_note(const char *message);
/* 0 = no saved choice, 1 = English, 2 = Russian. Per-user application setting. */
int32_t hw_preferences_language(void);
int32_t hw_preferences_system_russian(void);
void hw_preferences_set_language(int32_t language);

#ifdef __cplusplus
}
#endif
#endif

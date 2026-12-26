#ifndef HMI_GRAPHICS_PORT_H
#define HMI_GRAPHICS_PORT_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef enum {
    GRAPHICS_NOT_STARTED=0, GRAPHICS_READY, GRAPHICS_INIT_FAILED,
    GRAPHICS_LOCK_FAILED, GRAPHICS_UI_FAILED, GRAPHICS_BACKLIGHT_FAILED,
    GRAPHICS_BAD_ARGUMENT
} graphics_status_t;
typedef bool (*graphics_create_fn)(void *context);
/* Composition-root startup, once, before producers. Owns panel/adapter
 * registration, GUI creation under the adapter lock and backlight enable.
 * Partial startup failure is latched; no unsafe restart/teardown. */
graphics_status_t graphics_start(graphics_create_fn create,void *context);
/* Bind once in the UI creation callback, under the LVGL lock. */
typedef bool (*graphics_light_fn)(uint64_t now_ms);
/* Called on the LVGL thread only after a successful hardware transition.
 * The observer receives the final state including the touch wake override. */
typedef void (*graphics_light_observer_fn)(bool lit,uint64_t now_ms);
bool graphics_bind_backlight(graphics_light_fn requested,graphics_light_observer_fn observer);
#ifdef __cplusplus
}
#endif
#endif

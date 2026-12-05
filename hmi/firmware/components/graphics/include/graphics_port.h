#ifndef HMI_GRAPHICS_PORT_H
#define HMI_GRAPHICS_PORT_H
#include <stdbool.h>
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
#ifdef __cplusplus
}
#endif
#endif

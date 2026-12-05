#ifndef HMI_GRAPHICS_LIFECYCLE_H
#define HMI_GRAPHICS_LIFECYCLE_H
#include "graphics_port.h"
#include <stddef.h>
typedef struct {
    void *context;
    bool (*init)(void *);
    bool (*lock)(void *);
    void (*unlock)(void *);
    bool (*backlight)(void *);
} graphics_backend_t;
/* Single startup owner; non-reentrant. No heap, callbacks under any
 * internal mutex, or direct board dependencies. */
graphics_status_t graphics_lifecycle_start(graphics_status_t *state,
    const graphics_backend_t *backend,graphics_create_fn create,void *context);
#endif

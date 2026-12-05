#include "graphics_lifecycle.h"
graphics_status_t graphics_lifecycle_start(graphics_status_t *state,
    const graphics_backend_t *b,graphics_create_fn create,void *context)
{
    if(!state||!b||!b->init||!b->lock||!b->unlock||!b->backlight||!create)
        return GRAPHICS_BAD_ARGUMENT;
    if(*state!=GRAPHICS_NOT_STARTED)return *state;
    if(!b->init(b->context))return *state=GRAPHICS_INIT_FAILED;
    if(!b->lock(b->context))return *state=GRAPHICS_LOCK_FAILED;
    const bool created=create(context);
    b->unlock(b->context);
    if(!created)return *state=GRAPHICS_UI_FAILED;
    if(!b->backlight(b->context))return *state=GRAPHICS_BACKLIGHT_FAILED;
    return *state=GRAPHICS_READY;
}

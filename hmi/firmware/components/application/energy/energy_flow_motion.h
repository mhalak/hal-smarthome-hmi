#pragma once
#include <stdint.h>
#include "energy_view_model.h"

enum { ENERGY_MOTION_DOTS=3, ENERGY_MOTION_PERIOD_MS=1000 };
typedef enum {
    ENERGY_MOTION_STOP=0, ENERGY_MOTION_LEFT=-1, ENERGY_MOTION_RIGHT=1
} energy_motion_direction_t;

static inline energy_motion_direction_t energy_pv_motion(energy_display_reading_t r)
{
    return energy_display_valid(r)&&r.watts>0?ENERGY_MOTION_RIGHT:ENERGY_MOTION_STOP;
}
static inline energy_motion_direction_t energy_grid_motion(energy_display_reading_t r)
{
    const energy_grid_direction_t d=energy_grid_direction(r);
    return d==ENERGY_DIR_IMPORT?ENERGY_MOTION_LEFT:
           d==ENERGY_DIR_EXPORT?ENERGY_MOTION_RIGHT:ENERGY_MOTION_STOP;
}
static inline uint32_t energy_motion_elapsed(uint32_t now,uint32_t start)
{
    return now-start;
}
/* Qualitative motion: speed does not encode power magnitude. */
static inline int energy_motion_position(energy_motion_direction_t dir,uint32_t elapsed,
                                         int travel,unsigned dot)
{
    if(dir==ENERGY_MOTION_STOP||travel<0||dot>=ENERGY_MOTION_DOTS)return -1;
    const uint32_t phase=(elapsed%ENERGY_MOTION_PERIOD_MS+
        dot*ENERGY_MOTION_PERIOD_MS/ENERGY_MOTION_DOTS)%ENERGY_MOTION_PERIOD_MS;
    const int position=(int)((int64_t)travel*phase/ENERGY_MOTION_PERIOD_MS);
    return dir==ENERGY_MOTION_LEFT?travel-position:position;
}

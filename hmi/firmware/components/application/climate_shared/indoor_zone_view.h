#pragma once
#include "lvgl.h"
#include "hvac_view_model.h"

/* Single shared zone screen and two overview entry points. LVGL thread only.
 * Zone samples are consumed synchronously, not retained as borrowed pointers. */
void indoor_zone_shared_create(lv_obj_t *details_parent,lv_event_cb_t open_cb,
                               void (*select_cb)(int step));
void indoor_zone_shared_add_summary(lv_obj_t *parent);
void indoor_zone_shared_render(const indoor_zone_t *zones,size_t count,bool simulated,int step);

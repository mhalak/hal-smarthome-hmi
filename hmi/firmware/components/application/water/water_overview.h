#pragma once
#include "lvgl.h"
#include "water_view_model.h"
#include "gmr_water.h"
void water_overview_snapshot(const gmr_water_t *water);

/* Call on LVGL thread. Data is borrowed only for the duration of render. */
void water_overview_create(lv_obj_t *parent);
void water_overview_render(const water_display_data_t *data);
void water_overview_close_details(void);
void water_overview_poll_valve(void);

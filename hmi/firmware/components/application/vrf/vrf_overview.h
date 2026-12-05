#pragma once
#include "lvgl.h"
#include "vrf_view_model.h"

/* LVGL thread only. Render consumes borrowed data synchronously. */
void vrf_overview_create(lv_obj_t *parent);
void vrf_overview_render(const vrf_display_data_t *data);
void vrf_overview_close_details(void);

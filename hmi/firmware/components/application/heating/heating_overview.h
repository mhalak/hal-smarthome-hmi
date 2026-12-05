#pragma once
#include "lvgl.h"
#include "hvac_view_model.h"

/* LVGL thread only; render consumes data synchronously. */
void heating_overview_create(lv_obj_t *parent);
void heating_overview_render(const hvac_display_data_t *data);

#pragma once
#include "lvgl.h"
#include "cabinet_view_model.h"

/* LVGL thread only. Inventory and live arrays must remain immutable and alive
 * until the next render replaces them; the descriptor itself is copied.
 * A future inventory/cache owner is responsible for that lifetime. */
void cabinet_overview_create(lv_obj_t *parent);
void cabinet_overview_render(const cab_display_data_t *data);
void cabinet_overview_close_details(void);
void cabinet_overview_sync(bool active,uint64_t now_ms);

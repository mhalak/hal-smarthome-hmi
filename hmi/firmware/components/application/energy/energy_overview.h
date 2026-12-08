#pragma once
#include "lvgl.h"
#include "energy_view_model.h"

#ifdef __cplusplus
extern "C" {
#endif
/* Single instance, called with the LVGL adapter lock held. The caller retains
 * ownership of all data; render copies values into widgets synchronously.
 */
void energy_overview_create(lv_obj_t *parent);
/* Configure power bindings, not topology visibility, before creating the view. */
void energy_overview_configure_power(bool pv,bool grid,bool house);
/* Energy settings: show the optional battery node. Off by default; takes
 * effect on the next render. */
void energy_overview_configure_battery(bool enabled);
/* Energy settings: show the solar plant. On by default; when off, the PV
 * node, chart series and day counter are hidden. Takes effect on the next
 * render. */
void energy_overview_configure_solar(bool shown);
/* Energy settings: grid connection limit in W. Flow pulses move at a constant
 * speed and are densest at this power; 0 keeps the current value. */
#define ENERGY_GRID_LIMIT_DEFAULT_W 13200u
void energy_overview_configure_grid_limit(uint32_t watts);
void energy_overview_render(const energy_display_data_t *data);
#ifdef __cplusplus
}
#endif

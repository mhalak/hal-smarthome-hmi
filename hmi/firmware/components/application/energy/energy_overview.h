#pragma once
#include "lvgl.h"
#include "energy_view_model.h"

#ifdef __cplusplus
extern "C" {
#endif
/* Single instance, called with the LVGL adapter lock held. The caller retains
 * ownership of all data; render copies values into widgets synchronously.
 */
bool energy_overview_on_screen(void);
void energy_overview_animate(bool enable);
void energy_overview_create(lv_obj_t *parent);
/* Configure power bindings, not topology visibility, before creating the view. */
void energy_overview_configure_power(bool pv,bool grid,bool house);
/* Energy settings: enable optional battery telemetry. Off by default; takes
 * effect on the next render. */
void energy_overview_configure_battery(bool enabled);
/* Energy settings: enable solar telemetry. On by default. When off, PV
 * stays muted with an empty counter and no series. Takes effect on the next
 * render. */
void energy_overview_configure_solar(bool shown);
/* Energy settings: grid connection limit in W. Flow pulses move at a constant
 * speed and are densest at this power; 0 keeps the current value. */
#define ENERGY_GRID_LIMIT_DEFAULT_W 13200u
void energy_overview_configure_grid_limit(uint32_t watts);
/* Energy settings: main fuse per phase in A (6 - 63); the PHASES card and the
 * current chart measure each phase against it, in kW against fuse x 230 V.
 * Out-of-range values keep 25 A. Takes effect on the next render. */
void energy_overview_configure_phase_fuse(uint32_t amps);
/* PHASES card and chart unit: phase current in A, or power in kW (default).
 * Set by the kW | A toggle; takes effect on the next render. */
void energy_overview_select_unit(bool amps);
void energy_overview_render(const energy_display_data_t *data);
#ifdef __cplusplus
}
#endif

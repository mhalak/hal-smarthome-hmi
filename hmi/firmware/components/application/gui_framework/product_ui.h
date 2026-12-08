#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Serialized boot only: register fixed simulation power entities before dynamic inventory. */
bool product_ui_prepare_bench(void);
void product_ui_configure_energy(bool pv,bool grid,bool house);
/* Boot-time snapshot of the telemetry bank; a negative offset means unassigned. */
void product_ui_configure_sensor_registers(int unit,int bank,const int offsets[4],const int widths[4]);

struct hmi_gmr_config;
/* LVGL thread only; config is borrowed for the GUI lifetime, or NULL when
 * no dynamic inventory is commissioned. */
bool product_ui_create(bool (*monotonic_ms)(uint64_t *),struct hmi_gmr_config *config);

/* LVGL-thread-only: explicit interaction enters or extends MANUAL. */
void product_ui_note_input(void);

#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Serialized boot only: register fixed simulation power entities before dynamic inventory. */
bool product_ui_prepare_bench(void);

struct hmi_gmr_config;
/* LVGL thread only; config is borrowed for the GUI lifetime, or NULL when
 * no dynamic inventory is commissioned. */
bool product_ui_create(bool (*monotonic_ms)(uint64_t *),struct hmi_gmr_config *config);

/* LVGL-thread-only: explicit interaction enters or extends MANUAL. */
void product_ui_note_input(void);

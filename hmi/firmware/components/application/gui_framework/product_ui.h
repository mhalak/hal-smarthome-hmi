#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Serialized boot only: register fixed simulation power entities before dynamic inventory. */
bool product_ui_prepare_bench(void);

/* LVGL thread only; true once registered dashboards and navigation are ready. */
bool product_ui_create(bool (*monotonic_ms)(uint64_t *));

/* LVGL-thread-only: explicit interaction enters or extends MANUAL. */
void product_ui_note_input(void);

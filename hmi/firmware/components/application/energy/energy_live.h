#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "product_ui.h"
#ifdef __cplusplus
extern "C" {
#endif
/* LVGL thread only. Clock comes from the composition root and shares the
 * transport's 64-bit monotonic domain. Cached values are for display only. */
typedef bool (*energy_clock_fn)(uint64_t *now_ms);
/* Before GUI/producers, on the serialized boot owner only. */
bool energy_live_prepare_bench(void);
void energy_live_select(bool visible);
unsigned energy_live_warning(void);
void energy_live_start(energy_clock_fn clock);
/* Before start; see product_ui_bind_energy_history. No-op on the bench. */
void energy_live_bind_history(const product_energy_history_port_t *port);
void energy_live_next_case(void); /* no-op in production */
/* Live chart: switch the time base 1 h -> 6 h -> 24 h -> 1 h; no-op on the bench. */
void energy_live_next_span(void);
/* Render again now, e.g. after the kW | A toggle; no-op before start. */
void energy_live_refresh(void);
#ifdef __cplusplus
}
#endif

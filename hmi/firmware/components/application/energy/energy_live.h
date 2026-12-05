#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* LVGL thread only. Clock comes from the composition root and shares the
 * transport's 64-bit monotonic domain. No secondary live snapshot cache. */
typedef bool (*energy_clock_fn)(uint64_t *now_ms);
/* Before GUI/producers, on the serialized boot owner only. */
bool energy_live_prepare_bench(void);
void energy_live_start(energy_clock_fn clock);
void energy_live_next_case(void); /* no-op in production */
#ifdef __cplusplus
}
#endif

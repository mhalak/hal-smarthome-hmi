#ifndef HMI_ENERGY_GMR_BENCH_H
#define HMI_ENERGY_GMR_BENCH_H
#include "energy_gmr.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Bench-only linked code. Register on a fresh isolated registry, never on a
 * running production transport. The current power values traverse GMR; legacy
 * synthetic consumers/history remain explicitly labelled demonstration data. */
gmr_result_t energy_gmr_bench_register(gmr_t *registry);
gmr_result_t energy_gmr_bench_case(gmr_t *registry,unsigned scenario,uint64_t now_ms,energy_display_data_t *out);
#ifdef __cplusplus
}
#endif
#endif

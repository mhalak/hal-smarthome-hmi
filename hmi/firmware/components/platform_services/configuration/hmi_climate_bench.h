#ifndef HMI_CLIMATE_BENCH_H
#define HMI_CLIMATE_BENCH_H
#include "hmi_gmr_config.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Bench-only synthetic range and seed. Caller provides isolated storage and
 * registry, no real transport. Boot before producers. Seed revision 1 only
 * after verified absence; never overwrite existing/corrupt inventory.
 * On success caller owns *out; on failure *out remains NULL. All storage
 * port and key lifetimes must cover the returned manager's lifetime. */
hmi_gmr_config_status_t hmi_climate_bench_boot(gmr_t *registry,
    const hmi_record_store_t *store,hmi_gmr_config_t **out);
#ifdef __cplusplus
}
#endif
#endif

#ifndef HMI_CLIMATE_GMR_BENCH_H
#define HMI_CLIMATE_GMR_BENCH_H
#include "climate_gmr.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Bench-only. Publish deterministic synthetic telemetry for every currently
 * configured zone (no fixed instance list), one revision-fenced batch.
 * Uses simulator actor only. Must never be invoked on a production registry. */
gmr_result_t climate_gmr_bench_publish(hmi_gmr_config_t *config,gmr_t *registry,
    uint64_t now,climate_gmr_workspace_t *work,climate_gmr_snapshot_t *snapshot);
#ifdef __cplusplus
}
#endif
#endif

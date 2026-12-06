#ifndef HMI_CLIMATE_GMR_H
#define HMI_CLIMATE_GMR_H
#include "hvac_view_model.h"
#include "hmi_gmr_config.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Four fields per zone, at most 32 zones in the default 128-slot registry.
 * Larger inventories are explicitly refused, not partially displayed. */
enum { CLIMATE_GMR_MAX_ZONES=32 };
typedef struct {
    char id[GMR_COLLECTION_ID_CAP],label[GMR_DISPLAY_CAP],floor[GMR_TEXT_CAP];
} climate_gmr_identity_t;
typedef struct {
    size_t count;
    uint64_t manifest_revision,registry_revision;
    climate_gmr_identity_t identity[CLIMATE_GMR_MAX_ZONES];
    indoor_zone_t zones[CLIMATE_GMR_MAX_ZONES];
} climate_gmr_snapshot_t;
typedef struct {
    hmi_collection_row_t rows[HMI_COLLECTION_PAGE_MAX];
    gmr_handle_t handles[CLIMATE_GMR_MAX_ZONES];
    gmr_sample_t samples[CLIMATE_GMR_MAX_ZONES];
} climate_gmr_workspace_t;
/* Caller-owned reusable buffers, one task per pair. All temperatures come
 * from one GMR batch fenced to the copied manifest. No borrowed config
 * pointers. Snapshot zones point to its own identity array: do not copy by
 * value. On any failure count=0. No heap allocation or storage access. */
gmr_result_t climate_gmr_read(hmi_gmr_config_t *config,gmr_t *registry,uint64_t now,
    climate_gmr_workspace_t *work,climate_gmr_snapshot_t *out);
/* Single GUI-thread polling state. Only the visible values and revisions are
 * retained, not borrowed pointers. A failed read produces an empty snapshot. */
typedef struct {
    bool initialized;
    size_t count;
    uint64_t manifest_revision,registry_revision;
    hvac_reading_t readings[CLIMATE_GMR_MAX_ZONES];
} climate_gmr_poll_state_t;
typedef gmr_result_t (*climate_gmr_producer_fn)(hmi_gmr_config_t *,gmr_t *,uint64_t,
    climate_gmr_workspace_t *,climate_gmr_snapshot_t *);
/* Optional producer is bench-only; production passes NULL. Return true on
 * first poll or a visible change, so unchanged ticks do not rebuild widgets. */
bool climate_gmr_poll(climate_gmr_poll_state_t *state,hmi_gmr_config_t *config,gmr_t *registry,
    bool time_ok,uint64_t now,climate_gmr_workspace_t *work,climate_gmr_snapshot_t *out,
    climate_gmr_producer_fn producer);
#ifdef __cplusplus
}
#endif
#endif

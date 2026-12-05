#ifndef HMI_ENERGY_GMR_H
#define HMI_ENERGY_GMR_H
#include "gmr_data.h"
#include "energy_view_model.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Canonical power entities, independent of physical addresses/topics. All
 * present compatible samples are read in one revision-fenced batch.
 * Freshness uses the same monotonic receive clock as the transport, with
 * Energy's 30 s ceiling in addition to registry quality/TTL. No UTC is
 * fabricated; source-UTC validation remains upstream until trusted sync.
 * No derived house total, history or consumer data without verified sources. */
void energy_gmr_read(gmr_t *registry,uint64_t now_ms,energy_display_data_t *out);
#ifdef __cplusplus
}
#endif
#endif

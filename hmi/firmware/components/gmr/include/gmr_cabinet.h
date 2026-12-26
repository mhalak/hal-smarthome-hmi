#ifndef SMARTHOME_GMR_CABINET_H
#define SMARTHOME_GMR_CABINET_H
#include "gmr_types.h"
#ifdef __cplusplus
extern "C" {
#endif

enum {
    GMR_CABINET_VIEW=2000, GMR_CABINET_FEEDBACK=2020, GMR_CABINET_WORDS=20,
    GMR_CABINET_SLOTS=10, GMR_CABINET_ACTIVE=1, GMR_CABINET_EXPANDED=2,
    GMR_CABINET_POPUP=4, GMR_CABINET_EXPIRY_MS=5000
};
typedef struct {
    uint16_t flags,ids[GMR_CABINET_SLOTS]; /* selection, then nine visible rows */
    uint32_t map_id,filter_revision; /* filter_revision is local to the presenter */
} gmr_cabinet_view_t;
typedef struct {
    uint16_t ids[GMR_CABINET_SLOTS],on,valid,age_ms[GMR_CABINET_SLOTS];
    /* Identity and feedback are sampled together under the same registry guard. */
    uint16_t flags;
    uint32_t session,revision,map_id;
} gmr_cabinet_output_t;

/* One panel, one registry. Bind at boot before starting the GUI or transport.
 * All other calls are task safe. The owner never issues an equipment command. */
bool gmr_cabinet_start(gmr_t *registry,uint32_t session,uint64_t now_ms);
bool gmr_cabinet_bound(gmr_t *registry);
/* Lock-free scheduling hint only. The transport always re-reads the view. */
bool gmr_cabinet_active(void);
bool gmr_cabinet_publish(const gmr_cabinet_view_t *view,uint64_t now_ms);
/* Suppress interest during panel sleep. Wake requires a fresh GUI publication. */
void gmr_cabinet_display(bool visible,uint64_t now_ms);
bool gmr_cabinet_view(gmr_t *registry,uint16_t words[GMR_CABINET_WORDS]);
bool gmr_cabinet_feedback(gmr_t *registry,const uint16_t words[GMR_CABINET_WORDS],uint64_t now_ms);
bool gmr_cabinet_sample(uint64_t now_ms,gmr_cabinet_output_t *out);
void gmr_cabinet_disconnect(gmr_t *registry,uint64_t now_ms);

#ifdef __cplusplus
}
#endif
#endif

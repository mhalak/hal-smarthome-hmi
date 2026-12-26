#ifndef HMI_DIAGNOSTICS_STATUS_MODEL_H
#define HMI_DIAGNOSTICS_STATUS_MODEL_H
#include "diagnostics_manager.h"
#include "diagnostic_core.h"
bool hmi_diag_format_history(const hmi_dcore_dtc_t *rows,size_t count,bool storage,char *text,size_t cap);

/* Enough for the bounded full snapshot, including all 16 active errors. */
enum { HMI_DIAG_TEXT_CAP=6144 };
/* Formats only copied data. On incomplete output, return false and clear text. */
bool hmi_diag_format_status(const hmi_diag_snapshot_t *snapshot,char *text,size_t cap);
const char *hmi_diag_source_health(hmi_diag_link_state_t state);

typedef struct {
    char time[28],note[60];
    const char *layer,*state;
} hmi_diag_link_row_t;
void hmi_diag_format_link(const hmi_diag_status_t *now,const hmi_diag_link_event_t *event,
                          hmi_diag_link_row_t *out);
void hmi_diag_duration(uint64_t ms,char text[32]);
#endif

#ifndef HMI_DIAGNOSTICS_STATUS_MODEL_H
#define HMI_DIAGNOSTICS_STATUS_MODEL_H
#include "diagnostics_manager.h"

/* Enough for the bounded full snapshot, including all 16 active errors. */
enum { HMI_DIAG_TEXT_CAP=4096 };
/* Formats only copied data. On incomplete output, return false and clear text. */
bool hmi_diag_format_status(const hmi_diag_snapshot_t *snapshot,char *text,size_t cap);
const char *hmi_diag_source_health(hmi_diag_link_state_t state);
#endif

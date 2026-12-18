#ifndef HMI_DIAGNOSTIC_HISTORY_H
#define HMI_DIAGNOSTIC_HISTORY_H
#include "diagnostic_core.h"

/* One immutable prior-boot baseline. Restore once before exposing the UI.
 * Pass NULL/0 for absent, NULL/nonzero for unreadable storage. */
enum { HMI_DTC_RECORD_CAP=9+HMI_DCORE_DTCS*34 };
bool hmi_dtc_history_restore(const uint8_t *record,size_t size);
bool hmi_dtc_history_available(void);
size_t hmi_dtc_history_rows(hmi_dcore_t *core,hmi_dcore_dtc_t rows[HMI_DCORE_DTCS]);
/* Sole writer: low-priority diagnostics task. Never call from the GUI or an ISR. */
void hmi_dtc_history_tick(hmi_dcore_t *core,uint32_t seconds,bool (*save)(const uint8_t *,size_t));
#endif

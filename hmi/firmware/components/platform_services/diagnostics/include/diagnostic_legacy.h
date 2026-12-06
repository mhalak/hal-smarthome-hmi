#ifndef HMI_DIAGNOSTIC_LEGACY_H
#define HMI_DIAGNOSTIC_LEGACY_H
#include <stdint.h>

#include "diagnostics_manager.h"

#ifdef __cplusplus
extern "C" {
#endif
/* Stable DTC ID for an existing source/code pair, or 0 if the pair has no mapping. The table mirrors the `legacy`
 * section of diagnostic_ids.json (checked by a unit test); legacy values are never reinterpreted as IDs. */
uint32_t hmi_dcore_legacy_id(hmi_diag_source_t source, uint32_t code);
#ifdef __cplusplus
}
#endif
#endif

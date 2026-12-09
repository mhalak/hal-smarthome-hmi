#ifndef HMI_DIAGNOSTICS_LOG_H
#define HMI_DIAGNOSTICS_LOG_H
#include "diagnostics_manager.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Large enough for the longest possible line with every metric known. */
enum { HMI_DIAG_LOG_LINE_CAP=1024 };
/* One machine-parsable line for the serial console: "HMI_PERF key=value key=value ...", no
 * spaces inside values, "na" for an unmeasured value, no newline. Only copied data is
 * formatted. On incomplete output returns false and writes an empty string. */
bool diagnostics_format_log_line(const hmi_diag_snapshot_t *snapshot,char *text,size_t cap);
#ifdef __cplusplus
}
#endif
#endif

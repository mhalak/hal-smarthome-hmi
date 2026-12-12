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
/* Optional second line, "HMI_PERF_DETAIL ...", at the same cadence (#114): completion-to-completion
 * intervals of rendered refreshes over the last window, with a sparse 1 ms histogram so a host can
 * combine windows before computing percentiles. The plain data struct keeps this component
 * independent of the graphics component; the System Manager fills it. */
enum { HMI_DIAG_INTERVAL_BINS=100, HMI_DIAG_DETAIL_LINE_CAP=2048 };
/* Window delta of one timed span; !known = never observed, printed "na" (not as zero). */
enum { HMI_DIAG_SPAN_RENDER,HMI_DIAG_SPAN_FLUSH,HMI_DIAG_SPAN_WAIT,HMI_DIAG_SPAN_GMR_READ,
       HMI_DIAG_SPAN_HISTORY_ADD,HMI_DIAG_SPAN_HISTORY_VIEW,HMI_DIAG_SPAN_HISTORY_ENCODE,
       HMI_DIAG_SPAN_APPLY,HMI_DIAG_SPAN_COUNT };
typedef struct { bool known; uint32_t count,sum_us,max_us; } hmi_diag_span_t;
typedef struct {
    bool known;
    uint32_t samples,overflow,idle_gaps,p50_us,p95_us,p99_us,max_us;
    uint32_t bins[HMI_DIAG_INTERVAL_BINS+1];    /* last bin = overflow */
    /* Opt-in GUI work counters (window deltas); ui_known false when not compiled in. */
    bool ui_known;
    uint32_t ui_cb,ui_draw,ui_phase,ui_rect,ui_area,ui_full,ui_chart,ui_skip;
    hmi_diag_span_t span[HMI_DIAG_SPAN_COUNT];
} hmi_diag_interval_detail_t;
bool diagnostics_format_detail_line(bool uptime_known,uint64_t uptime_ms,const hmi_diag_interval_detail_t *detail,
    char *text,size_t cap);
#ifdef __cplusplus
}
#endif
#endif

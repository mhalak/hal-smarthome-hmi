#ifndef HMI_GRAPHICS_PERF_H
#define HMI_GRAPHICS_PERF_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Refresh statistics of the display pipeline (frames per second, refresh duration).
 * The accumulator below is portable and unsynchronized: one writer (the render
 * thread) and readers must be serialized by the owner. graphics_perf_read() is the
 * synchronized firmware entry point. A "frame" is one LVGL refresh cycle that
 * rendered something; an idle, unchanged screen therefore reports 0 fps, not a
 * fixed refresh rate. Timestamps are monotonic microseconds; zero is valid. */
enum { GRAPHICS_PERF_WINDOW_US=1000000, GRAPHICS_PERF_SLOW_US=33333 };
/* Completion-to-completion intervals of rendered refreshes (#114). Fixed bins of 1 ms:
 * bin n holds [n ms, n+1 ms); the last bin is the overflow (>= GRAPHICS_PERF_BINS ms). An
 * interval of GRAPHICS_PERF_IDLE_US or more is an idle gap, counted apart and not a sample, so
 * idle periods and page transitions never enter continuous-animation percentiles. */
enum { GRAPHICS_PERF_BINS=100, GRAPHICS_PERF_IDLE_US=1000000 };
typedef struct {
    bool valid;                 /* window: a full window has completed; total: samples > 0 */
    uint32_t samples,overflow,idle_gaps;
    uint32_t max_us;            /* exact */
    /* Nearest-rank percentiles on the upper bin edge, clamped to the exact maximum. */
    uint32_t p50_us,p95_us,p99_us;
    uint32_t bins[GRAPHICS_PERF_BINS+1];
} graphics_perf_interval_t;
/* Spans observed on the display pipeline through public LVGL display events (#114). A span with
 * count 0 was never observed and is reported as unavailable, never as zero. Elapsed time is not
 * exclusive CPU cost: a span can include time spent preempted or waiting. */
enum { GRAPHICS_SPAN_RENDER,GRAPHICS_SPAN_FLUSH,GRAPHICS_SPAN_WAIT,GRAPHICS_SPAN_COUNT };
typedef struct { uint32_t count,sum_us,max_us; } graphics_perf_span_t;   /* cumulative, wraps at 2^32 */
typedef struct {
    bool started;
    uint64_t window_start_us;
    uint32_t window_frames;
    uint64_t window_sum_us;
    uint32_t window_max_us;
    /* Last completed window. */
    bool valid;
    uint32_t fps_x10,avg_us,max_us;
    /* Since boot. */
    uint32_t worst_us,slow_frames;
    uint64_t frames_total;
    /* Interval statistics: current window, last completed window, since reset. */
    bool have_prev;
    uint64_t prev_us;
    graphics_perf_interval_t cur,last,total;
    graphics_perf_span_t span[GRAPHICS_SPAN_COUNT];
    uint64_t span_start_us[GRAPHICS_SPAN_COUNT];
    bool span_open[GRAPHICS_SPAN_COUNT];
} graphics_perf_t;
typedef struct {
    bool valid;             /* false until the first full window has completed */
    uint32_t fps_x10;       /* frames per second over the last window, x10 */
    uint32_t render_avg_us,render_max_us,render_worst_us,slow_frames;
    uint64_t frames_total;
} graphics_perf_snapshot_t;
void graphics_perf_reset(graphics_perf_t *p);
/* Record one refresh that took render_us, finished at now_us. */
void graphics_perf_frame(graphics_perf_t *p,uint64_t now_us,uint32_t render_us);
/* Close the current window when it is at least one second old (so an idle screen decays to 0
 * fps) and copy the result. */
void graphics_perf_snapshot(graphics_perf_t *p,uint64_t now_us,graphics_perf_snapshot_t *out);
/* Open and close one span. An end without a begin or before it, and an unknown id, record nothing. */
void graphics_perf_span_begin(graphics_perf_t *p,unsigned id,uint64_t now_us);
void graphics_perf_span_end(graphics_perf_t *p,unsigned id,uint64_t now_us);
void graphics_perf_spans(const graphics_perf_t *p,graphics_perf_span_t out[GRAPHICS_SPAN_COUNT]);
/* Thread-safe read of the cumulative spans; false before graphics has started. */
bool graphics_perf_spans_read(graphics_perf_span_t out[GRAPHICS_SPAN_COUNT]);
/* Interval statistics of the last completed window and since reset; either output may be NULL.
 * Windows are combined as histograms before the percentiles are computed. */
void graphics_perf_interval_snapshot(graphics_perf_t *p,uint64_t now_us,graphics_perf_interval_t *window,
    graphics_perf_interval_t *total);
/* Thread-safe read of the interval statistics; false before graphics has started. */
bool graphics_perf_interval_read(graphics_perf_interval_t *window,graphics_perf_interval_t *total);
/* Thread-safe read of the live display statistics; false before graphics has started. */
bool graphics_perf_read(graphics_perf_snapshot_t *out);
#ifdef __cplusplus
}
#endif
#endif

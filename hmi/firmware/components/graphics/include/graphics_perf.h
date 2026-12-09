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
/* Thread-safe read of the live display statistics; false before graphics has started. */
bool graphics_perf_read(graphics_perf_snapshot_t *out);
#ifdef __cplusplus
}
#endif
#endif

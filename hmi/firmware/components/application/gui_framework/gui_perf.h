#ifndef HMI_GUI_PERF_H
#define HMI_GUI_PERF_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Opt-in GUI work counters for performance measurement (#114). Written only by the LVGL task
 * (single writer, no locking, no allocation, no logging); any task may read a snapshot. 32-bit
 * words are read atomically on the target, a snapshot may mix two adjacent updates, and every
 * value wraps at 2^32: always compare snapshots with gui_perf_delta(). A callback count is work
 * done, never visible FPS. Call sites use the GUI_PERF_* macros, which compile to nothing unless
 * CONFIG_HMI_UI_PERF_COUNTERS is set. */
enum {
    GUI_PERF_ANIM_CALLBACKS,    /* animation timer callbacks, including those that return early */
    GUI_PERF_ANIM_DRAWS,        /* flow draws; one per clip, so a frame can count several */
    GUI_PERF_ANIM_PHASES,       /* distinct pulse phases actually drawn */
    GUI_PERF_RECTS,             /* requested invalidation rectangles, before LVGL merges them */
    GUI_PERF_FULL_BODY,         /* whole-body invalidations */
    GUI_PERF_CHART_BUILDS,      /* chart draw passes */
    GUI_PERF_CULLED,            /* drawing primitives skipped because they were off the clip area */
    GUI_PERF_COUNTER_COUNT
};
enum {
    GUI_PERF_SPAN_GMR_READ,
    GUI_PERF_SPAN_HISTORY_ADD,
    GUI_PERF_SPAN_HISTORY_VIEW, /* aggregation of the history into chart points */
    GUI_PERF_SPAN_HISTORY_ENCODE,
    GUI_PERF_SPAN_UI_APPLY,
    GUI_PERF_SPAN_COUNT
};
typedef struct { uint32_t count,sum_us,max_us; } gui_perf_span_t;
typedef struct {
    uint32_t counter[GUI_PERF_COUNTER_COUNT];
    uint32_t area_px;           /* summed rectangle area before merging: an upper bound, overlaps count twice */
    gui_perf_span_t span[GUI_PERF_SPAN_COUNT];
} gui_perf_snapshot_t;
void gui_perf_reset(void);
/* Monotonic microsecond clock, injected by the composition root. Without it spans record nothing. */
void gui_perf_set_clock(uint64_t (*now_us)(void));
void gui_perf_count(unsigned id);
/* One requested invalidation rectangle, inclusive coordinates; an empty or inverted one counts 0 px. */
void gui_perf_rect(int32_t x1,int32_t y1,int32_t x2,int32_t y2);
/* One whole-body invalidation of area_px pixels (also counted as a rectangle). */
void gui_perf_full(uint32_t area_px);
/* One flow draw at `phase`; also counts a distinct phase when it differs from the previous draw. */
void gui_perf_phase(uint32_t phase);
uint64_t gui_perf_begin(void);
void gui_perf_end(unsigned span,uint64_t start_us);
void gui_perf_read(gui_perf_snapshot_t *out);
/* cur - prev, modulo 2^32. max_us is the since-boot maximum of cur. */
void gui_perf_delta(const gui_perf_snapshot_t *cur,const gui_perf_snapshot_t *prev,gui_perf_snapshot_t *out);
#ifdef CONFIG_HMI_UI_PERF_COUNTERS
#define GUI_PERF_COUNT(id) gui_perf_count(id)
#define GUI_PERF_RECT(x1,y1,x2,y2) gui_perf_rect((x1),(y1),(x2),(y2))
#define GUI_PERF_FULL(area) gui_perf_full(area)
#define GUI_PERF_PHASE(phase) gui_perf_phase(phase)
#define GUI_PERF_TIMED(span,statement) do{const uint64_t gui_perf_t0=gui_perf_begin();statement;gui_perf_end((span),gui_perf_t0);}while(0)
#else
#define GUI_PERF_COUNT(id) ((void)0)
#define GUI_PERF_RECT(x1,y1,x2,y2) ((void)0)
#define GUI_PERF_FULL(area) ((void)0)
#define GUI_PERF_PHASE(phase) ((void)0)
#define GUI_PERF_TIMED(span,statement) do{statement;}while(0)
#endif
#ifdef __cplusplus
}
#endif
#endif

#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Numeric data only, except for static page names supplied by the UI. */
typedef enum {
    HMI_EVT_PAGE, HMI_EVT_SLOT, HMI_EVT_REBASE, HMI_EVT_CHART, HMI_EVT_PAINT,
    HMI_EVT_REFRESH, HMI_EVT_HISTORY, HMI_EVT_CONFIG, HMI_EVT_RECORD, HMI_EVT_UI,
    HMI_EVT_RGB
} hmi_event_kind_t;

typedef struct {
    uint64_t us;
    uint32_t id,seq,dur_us,a,b;
    const char *page;
    hmi_event_kind_t kind;
} hmi_event_t;

/* Called from the VSYNC ISR only, without waiting for a task. */
void hmi_timeline_rgb(uint32_t seq,unsigned count,unsigned expected);

/* Task producers. Page names must be fixed, non-null, static literals. */
void hmi_timeline_page(const char *name);
uint64_t hmi_timeline_begin(void);
void hmi_timeline_span(hmi_event_kind_t kind,uint64_t start_us,uint32_t a,uint32_t b);
void hmi_timeline_refresh(uint64_t end_us,uint32_t duration_us,uint32_t frame,bool slow,uint32_t render_us);

/* One writer, one diagnostics consumer. The summary has its own slot so an
 * overloaded detail FIFO cannot hide the result of a checkpoint. */
typedef struct {
    uint64_t us,dur_us,write_us;
    uint32_t id,pages,bytes,max_us,slow,result,dropped;
    uint32_t omitted,refresh_omitted,slow_refresh,max_refresh_us;
    bool init,retry;
    uint8_t index; /* 0 untouched, 1 committed, 2 attempted without confirmation */
} hmi_history_cycle_t;

void hmi_timeline_history_begin(void);
void hmi_timeline_history_rebuild(void);
void hmi_timeline_history_index(void);
void hmi_timeline_history_end(uint32_t result);
bool hmi_timeline_history_pop(hmi_history_cycle_t *cycle);

/* The diagnostics task is the sole consumer. Loss is cumulative since boot. */
bool hmi_timeline_pop(hmi_event_t *event);
uint32_t hmi_timeline_dropped(void);

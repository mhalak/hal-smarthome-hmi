#include "gui_perf.h"
#include <stdbool.h>
#include <string.h>

static gui_perf_snapshot_t live;
static uint64_t (*clock_us)(void);
static bool have_phase;
static uint32_t last_phase;

void gui_perf_reset(void)
{
    memset(&live,0,sizeof live);
    have_phase=false;
    last_phase=0;
}
void gui_perf_set_clock(uint64_t (*now_us)(void)){clock_us=now_us;}
void gui_perf_count(unsigned id)
{
    if(id<GUI_PERF_COUNTER_COUNT)live.counter[id]++;
}
void gui_perf_rect(int32_t x1,int32_t y1,int32_t x2,int32_t y2)
{
    live.counter[GUI_PERF_RECTS]++;
    if(x2<x1||y2<y1)return;
    live.area_px+=(uint32_t)(x2-x1+1)*(uint32_t)(y2-y1+1);
}
void gui_perf_full(uint32_t area_px)
{
    live.counter[GUI_PERF_FULL_BODY]++;
    live.counter[GUI_PERF_RECTS]++;
    live.area_px+=area_px;
}
void gui_perf_phase(uint32_t phase)
{
    live.counter[GUI_PERF_ANIM_DRAWS]++;
    if(!have_phase||phase!=last_phase)live.counter[GUI_PERF_ANIM_PHASES]++;
    have_phase=true;
    last_phase=phase;
}
uint64_t gui_perf_begin(void){return clock_us?clock_us():0;}
void gui_perf_end(unsigned span,uint64_t start_us)
{
    if(!clock_us||span>=GUI_PERF_SPAN_COUNT)return;
    const uint64_t now=clock_us();
    if(now<start_us)return;                     /* a clock that stepped back records nothing */
    const uint64_t d=now-start_us;
    const uint32_t us=d>UINT32_MAX?UINT32_MAX:(uint32_t)d;
    gui_perf_span_t *s=&live.span[span];
    s->count++;
    s->sum_us+=us;
    if(us>s->max_us)s->max_us=us;
}
void gui_perf_read(gui_perf_snapshot_t *out){if(out)*out=live;}
void gui_perf_delta(const gui_perf_snapshot_t *cur,const gui_perf_snapshot_t *prev,gui_perf_snapshot_t *out)
{
    if(!cur||!prev||!out)return;
    for(unsigned i=0;i<GUI_PERF_COUNTER_COUNT;i++)out->counter[i]=cur->counter[i]-prev->counter[i];
    out->area_px=cur->area_px-prev->area_px;
    for(unsigned i=0;i<GUI_PERF_SPAN_COUNT;i++){
        out->span[i].count=cur->span[i].count-prev->span[i].count;
        out->span[i].sum_us=cur->span[i].sum_us-prev->span[i].sum_us;
        out->span[i].max_us=cur->span[i].max_us;
    }
}

#include "graphics_perf.h"
#include <string.h>

static void roll(graphics_perf_t *p,uint64_t now_us)
{
    if(!p->started){p->started=true;p->window_start_us=now_us;return;}
    if(now_us<p->window_start_us+GRAPHICS_PERF_WINDOW_US)return;
    const uint64_t elapsed=now_us-p->window_start_us;
    p->fps_x10=(uint32_t)(((uint64_t)p->window_frames*10u*1000000u+elapsed/2)/elapsed);
    p->avg_us=p->window_frames?(uint32_t)(p->window_sum_us/p->window_frames):0;
    p->max_us=p->window_max_us;
    p->valid=true;
    p->window_start_us=now_us;
    p->window_frames=0;p->window_sum_us=0;p->window_max_us=0;
}
void graphics_perf_reset(graphics_perf_t *p){if(p)memset(p,0,sizeof *p);}
void graphics_perf_frame(graphics_perf_t *p,uint64_t now_us,uint32_t render_us)
{
    if(!p)return;
    roll(p,now_us);
    p->window_frames++;
    p->window_sum_us+=render_us;
    if(render_us>p->window_max_us)p->window_max_us=render_us;
    if(render_us>p->worst_us)p->worst_us=render_us;
    if(render_us>GRAPHICS_PERF_SLOW_US&&p->slow_frames<UINT32_MAX)p->slow_frames++;
    p->frames_total++;
}
void graphics_perf_snapshot(graphics_perf_t *p,uint64_t now_us,graphics_perf_snapshot_t *out)
{
    if(!p||!out)return;
    roll(p,now_us);
    out->valid=p->valid;
    out->fps_x10=p->fps_x10;
    out->render_avg_us=p->avg_us;
    out->render_max_us=p->max_us;
    /* Never report a window maximum above the since-boot worst. */
    out->render_worst_us=p->worst_us>p->max_us?p->worst_us:p->max_us;
    out->slow_frames=p->slow_frames;
    out->frames_total=p->frames_total;
}

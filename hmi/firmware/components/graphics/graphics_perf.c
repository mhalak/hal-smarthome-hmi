#include "graphics_perf.h"
#include <string.h>

static void add_interval(graphics_perf_interval_t *h,uint32_t us)
{
    const uint32_t bin=us/1000u<GRAPHICS_PERF_BINS?us/1000u:GRAPHICS_PERF_BINS;
    h->bins[bin]++;
    if(bin==GRAPHICS_PERF_BINS)h->overflow++;
    h->samples++;
    if(us>h->max_us)h->max_us=us;
}
static uint32_t percentile(const graphics_perf_interval_t *h,uint32_t pct)
{
    if(!h->samples)return 0;
    const uint64_t rank=((uint64_t)h->samples*pct+99u)/100u;     /* nearest rank, 1-based */
    uint64_t seen=0;
    for(uint32_t i=0;i<=GRAPHICS_PERF_BINS;i++){
        seen+=h->bins[i];
        if(seen>=rank){
            const uint32_t upper=i==GRAPHICS_PERF_BINS?h->max_us:(i+1u)*1000u;
            return upper<h->max_us?upper:h->max_us;
        }
    }
    return h->max_us;
}
static void finish(graphics_perf_interval_t *h)
{
    h->p50_us=percentile(h,50);h->p95_us=percentile(h,95);h->p99_us=percentile(h,99);
}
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
    p->last=p->cur;
    p->last.valid=true;
    memset(&p->cur,0,sizeof p->cur);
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
    if(p->have_prev&&now_us>=p->prev_us){
        const uint64_t gap=now_us-p->prev_us;
        if(gap>=GRAPHICS_PERF_IDLE_US){p->cur.idle_gaps++;p->total.idle_gaps++;}
        else{add_interval(&p->cur,(uint32_t)gap);add_interval(&p->total,(uint32_t)gap);}
    }
    /* A clock that steps back yields no sample; the next interval restarts from here. */
    p->have_prev=true;
    p->prev_us=now_us;
}
void graphics_perf_interval_snapshot(graphics_perf_t *p,uint64_t now_us,graphics_perf_interval_t *window,
    graphics_perf_interval_t *total)
{
    if(!p)return;
    roll(p,now_us);
    if(window){*window=p->last;window->valid=p->valid;finish(window);}
    if(total){*total=p->total;total->valid=total->samples>0;finish(total);}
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
void graphics_perf_span_begin(graphics_perf_t *p,unsigned id,uint64_t now_us)
{
    if(!p||id>=GRAPHICS_SPAN_COUNT)return;
    p->span_start_us[id]=now_us;
    p->span_open[id]=true;
}
void graphics_perf_span_end(graphics_perf_t *p,unsigned id,uint64_t now_us)
{
    if(!p||id>=GRAPHICS_SPAN_COUNT||!p->span_open[id])return;
    p->span_open[id]=false;
    if(now_us<p->span_start_us[id])return;
    const uint64_t d=now_us-p->span_start_us[id];
    const uint32_t us=d>UINT32_MAX?UINT32_MAX:(uint32_t)d;
    graphics_perf_span_t *s=&p->span[id];
    s->count++;
    s->sum_us+=us;
    if(us>s->max_us)s->max_us=us;
}
void graphics_perf_spans(const graphics_perf_t *p,graphics_perf_span_t out[GRAPHICS_SPAN_COUNT])
{
    if(!p||!out)return;
    memcpy(out,p->span,sizeof p->span);
}

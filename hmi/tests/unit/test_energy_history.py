"""Host tests for the on-device energy history ring (live chart source)."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
MAIN = ROOT / "hmi/firmware/components/application/energy"

SOURCE = r"""
#include <assert.h>
#include <math.h>
#include "energy_history.h"
#include "energy_overview_model.h"
#define V(w) ((energy_display_reading_t){ENERGY_DISPLAY_VALID,(w)})
#define SLOT UINT64_C(75000)
#define HOUR UINT64_C(3600000)
static energy_display_data_t sample(energy_display_reading_t pv,energy_display_reading_t house,
                                    energy_display_reading_t grid)
{
    energy_display_data_t d={0};
    d.pv=pv; d.house=house; d.grid=grid;
    return d;
}
static bool missing(energy_display_reading_t r){ return r.state==ENERGY_DISPLAY_MISSING; }
static bool is(energy_display_reading_t r,double w){ return r.state==ENERGY_DISPLAY_VALID&&fabs(r.watts-w)<1e-3; }
static energy_history_t h;
static energy_display_hour_t out[ENERGY_CHART_POINTS];
static void grid_at(uint64_t t,double w){
    const energy_display_reading_t none={ENERGY_DISPLAY_MISSING,NAN};
    energy_display_data_t d=sample(none,V(w>0?w:0.0),V(w));
    energy_history_add(&h,t,&d);
}
static void test_scope_average(void){
    static energy_history_t samples;
    energy_history_view_cache_t cache={0};
    energy_display_data_t chart={.history=out,.history_weights=cache.weights};
    assert(missing(energy_chart_average(&chart,false)));
    energy_display_data_t d={.house=V(6000)};
    energy_history_add(&samples,0,&d);
    d.house=V(3000);
    energy_history_add(&samples,6*HOUR,&d);
    d.house=V(0);
    energy_history_add(&samples,8*HOUR-SLOT,&d);
    d.house=V(1000);
    d.phase_current[0]=V(4);
    d.phase_current[1]=V(0);
    d.phase_current[2]=V(-1);
    energy_history_add(&samples,8*HOUR,&d);
    /* Sparse and dense buckets must give each valid slot the same weight. */
    const energy_history_span_t spans[]={ENERGY_SPAN_1H,ENERGY_SPAN_6H,ENERGY_SPAN_24H,ENERGY_SPAN_1H};
    const double mean[]={500,4000.0/3,2500,500};
    for(size_t i=0;i<4;i++){
        chart.history_count=energy_history_view_cached(&samples,&cache,spans[i],out);
        assert(is(energy_chart_average(&chart,false),mean[i]));
        assert(is(energy_chart_average(&chart,true),2));
    }
    d.house=V(3000);
    energy_history_add(&samples,8*HOUR+1,&d);
    chart.history_count=energy_history_view_cached(&samples,&cache,ENERGY_SPAN_1H,out);
    assert(cache.rebuilt==1 && is(energy_chart_average(&chart,false),1000));
    /* Unweighted preview points use the same validity rules. */
    energy_display_hour_t points[4]={0};
    chart=(energy_display_data_t){.history=points,.history_count=4};
    points[0].house=V(NAN);
    points[1].house=(energy_display_reading_t){ENERGY_DISPLAY_STALE,200};
    points[2].house=(energy_display_reading_t){ENERGY_DISPLAY_INVALID,400};
    assert(missing(energy_chart_average(&chart,false)));
    points[3].house=V(0);
    assert(is(energy_chart_average(&chart,false),0));
    assert(missing(energy_chart_average(&chart,true)));
}
int main(void){
    test_scope_average();
    const energy_display_reading_t none={ENERGY_DISPLAY_MISSING,NAN},
        stale={ENERGY_DISPLAY_STALE,5000.0},invalid={ENERGY_DISPLAY_INVALID,5000.0},
        nan_valid={ENERGY_DISPLAY_VALID,NAN};
    /* One rolling buffer at the finest resolution: 48 slots per hour, 24 h. */
    assert(ENERGY_HISTORY_SLOT_MS==75000 && ENERGY_HISTORY_SLOTS==1152 && ENERGY_CHART_POINTS==48);
    assert(energy_history_span_slots(ENERGY_SPAN_1H)==48);
    assert(energy_history_span_slots(ENERGY_SPAN_6H)==288);
    assert(energy_history_span_slots(ENERGY_SPAN_24H)==1152);
    assert(energy_history_span_slots((energy_history_span_t)99)==1152);

    energy_history_reset(&h);
    /* Nothing recorded yet: no history at all. */
    assert(energy_history_view(&h,ENERGY_SPAN_1H,out)==0);
    assert(energy_history_view(NULL,ENERGY_SPAN_1H,out)==0 && energy_history_view(&h,ENERGY_SPAN_1H,NULL)==0);
    energy_history_add(NULL,0,NULL);
    energy_history_add(&h,1000,NULL);
    assert(energy_history_view(&h,ENERGY_SPAN_24H,out)==0);

    /* The current slot is the running average of valid samples, shown as "Now". */
    energy_display_data_t d=sample(none,V(1000.0),V(1000.0));
    energy_history_add(&h,1000,&d);
    d=sample(none,V(1000.0),V(3000.0));
    energy_history_add(&h,2000,&d);
    assert(energy_history_view(&h,ENERGY_SPAN_1H,out)==ENERGY_CHART_POINTS);
    assert(is(out[47].grid,2000.0) && is(out[47].house,1000.0) && missing(out[47].pv));
    for(int i=0;i<47;i++)assert(missing(out[i].grid)&&missing(out[i].house)&&missing(out[i].pv));
    /* Stale, invalid, missing and non-finite samples never count. */
    d=sample(stale,invalid,stale);
    energy_history_add(&h,3000,&d);
    d=sample(nan_valid,none,nan_valid);
    energy_history_add(&h,4000,&d);
    assert(energy_history_view(&h,ENERGY_SPAN_1H,out)==ENERGY_CHART_POINTS && is(out[47].grid,2000.0));
    /* Valid zero and negative export are data. */
    d=sample(V(0.0),V(1000.0),V(-1000.0));
    energy_history_add(&h,5000,&d);
    energy_history_view(&h,ENERGY_SPAN_1H,out);
    assert(is(out[47].pv,0.0) && is(out[47].grid,1000.0));

    /* A new slot closes the previous one; the 1 h view shows every slot. */
    grid_at(SLOT+5,500.0);
    energy_history_view(&h,ENERGY_SPAN_1H,out);
    assert(is(out[46].grid,1000.0) && is(out[46].pv,0.0) && is(out[47].grid,500.0) && missing(out[47].pv));
    /* Slots without samples stay gaps, never zero. */
    grid_at(3*SLOT,700.0);
    energy_history_view(&h,ENERGY_SPAN_1H,out);
    assert(is(out[44].grid,1000.0) && is(out[45].grid,500.0) && missing(out[46].grid) && is(out[47].grid,700.0));
    /* A clock that runs backwards is ignored rather than rewriting history. */
    grid_at(2*SLOT,9000.0);
    energy_history_view(&h,ENERGY_SPAN_1H,out);
    assert(is(out[47].grid,700.0) && missing(out[46].grid));

    /* Coarser bases average whole groups of slots, always 48 points:
     * 6 h = 6 slots (7.5 min) and 24 h = 24 slots (30 min) per point. */
    energy_history_reset(&h);
    for(uint64_t s=0;s<ENERGY_HISTORY_SLOTS;s++)grid_at(s*SLOT,(double)(s%6==5?600.0:0.0));
    assert(energy_history_view(&h,ENERGY_SPAN_6H,out)==ENERGY_CHART_POINTS);
    for(int i=0;i<48;i++)assert(is(out[i].grid,100.0));
    assert(energy_history_view(&h,ENERGY_SPAN_24H,out)==ENERGY_CHART_POINTS);
    for(int i=0;i<48;i++)assert(is(out[i].grid,100.0));
    energy_history_view(&h,ENERGY_SPAN_1H,out);
    assert(is(out[47].grid,600.0) && is(out[46].grid,0.0));
    /* A group averages only its valid slots; a group with none is a gap. */
    energy_history_reset(&h);
    grid_at(0,2400.0);
    grid_at(23*SLOT,1200.0);           /* same 24-slot group as slot 0 */
    energy_history_view(&h,ENERGY_SPAN_24H,out);
    assert(is(out[47].grid,1800.0));
    for(int i=0;i<47;i++)assert(missing(out[i].grid));
    energy_history_view(&h,ENERGY_SPAN_6H,out);
    assert(is(out[47].grid,1200.0) && missing(out[46].grid) && missing(out[45].grid) && is(out[44].grid,2400.0));

    /* The buffer rolls: a slot is visible for exactly 24 h in the 24 h view. */
    energy_history_reset(&h);
    grid_at(0,5000.0);
    grid_at((ENERGY_HISTORY_SLOTS-1)*SLOT,100.0);
    energy_history_view(&h,ENERGY_SPAN_24H,out);
    assert(is(out[0].grid,5000.0) && is(out[47].grid,100.0));
    grid_at(ENERGY_HISTORY_SLOTS*SLOT,100.0);
    energy_history_view(&h,ENERGY_SPAN_24H,out);
    assert(missing(out[0].grid) && is(out[47].grid,100.0));
    /* After a whole day without samples, only the current slot remains. */
    grid_at(60*HOUR,9000.0);
    energy_history_view(&h,ENERGY_SPAN_24H,out);
    assert(is(out[47].grid,9000.0));
    for(int i=0;i<47;i++)assert(missing(out[i].grid));
    energy_history_view(&h,ENERGY_SPAN_1H,out);
    for(int i=0;i<47;i++)assert(missing(out[i].grid));

    /* Phase currents: slot averages kept to 0.1 A, gaps stay gaps. */
    energy_history_reset(&h);
    d=sample(none,none,none);
    d.phase_current[0]=V(10.0); d.phase_current[1]=V(0.0); d.phase_current[2]=V(-1.0);
    energy_history_add(&h,0,&d);
    d.phase_current[0]=V(13.0); d.phase_current[1]=stale; d.phase_current[2]=nan_valid;
    energy_history_add(&h,1000,&d);
    energy_history_view(&h,ENERGY_SPAN_1H,out);
    assert(is(out[47].phase[0],11.5) && is(out[47].phase[1],0.0) && missing(out[47].phase[2]));
    for(int i=0;i<47;i++)assert(missing(out[i].phase[0])&&missing(out[i].phase[1]));
    d.phase_current[0]=V(2.04); d.phase_current[1]=none; d.phase_current[2]=V(4000.0);
    energy_history_add(&h,SLOT,&d);
    energy_history_view(&h,ENERGY_SPAN_1H,out);
    assert(is(out[46].phase[0],11.5) && is(out[46].phase[1],0.0) && missing(out[46].phase[2]));
    assert(is(out[47].phase[0],2.04) && is(out[47].phase[2],4000.0));
    energy_history_add(&h,2*SLOT,&d);
    energy_history_view(&h,ENERGY_SPAN_1H,out);
    assert(is(out[46].phase[0],2.0) && is(out[46].phase[2],3276.7) && missing(out[46].phase[1]));
    /* The 6 h view averages phase currents like powers. */
    energy_history_view(&h,ENERGY_SPAN_6H,out);
    assert(is(out[47].phase[0],(11.5+2.0+2.04)/3.0));
    assert(energy_history_deciamps(NAN)==ENERGY_HISTORY_GAP && energy_history_deciamps(-1e9f)==ENERGY_HISTORY_GAP+1);
    assert(isnan(energy_history_amps(ENERGY_HISTORY_GAP)) && energy_history_amps(125)==12.5);
    return 0;
}
"""


CACHE_SOURCE = r"""
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "energy_history.h"
#include "energy_history_record.h"

static uint32_t rng_state=12345u;
static uint32_t rnd(void){rng_state=rng_state*1664525u+1013904223u;return rng_state>>8;}
static energy_display_reading_t channel(void)
{
    switch(rnd()%12){
    case 0:return (energy_display_reading_t){ENERGY_DISPLAY_MISSING,NAN};
    case 1:return (energy_display_reading_t){ENERGY_DISPLAY_STALE,5000.0};
    case 2:return (energy_display_reading_t){ENERGY_DISPLAY_INVALID,1.0};
    case 3:return (energy_display_reading_t){ENERGY_DISPLAY_VALID,0.0};          /* valid zero */
    default:return (energy_display_reading_t){ENERGY_DISPLAY_VALID,(double)((int)(rnd()%8000)-3000)};  /* signed */
    }
}
static energy_display_data_t sample(void)
{
    energy_display_data_t d={0};
    d.pv=channel();d.house=channel();d.grid=channel();
    for(size_t k=0;k<3;k++){
        d.phase_current[k]=channel();
        if(rnd()%9==0)d.phase_current[k].watts=-1.0;       /* a negative current is not a reading */
    }
    return d;
}
static bool same(energy_display_reading_t a,energy_display_reading_t b)
{
    if(a.state!=b.state)return false;
    if(isnan(a.watts)||isnan(b.watts))return isnan(a.watts)&&isnan(b.watts);
    return a.watts==b.watts;
}
static bool same_view(const energy_display_hour_t *a,const energy_display_hour_t *b)
{
    for(size_t i=0;i<ENERGY_CHART_POINTS;i++){
        if(!same(a[i].pv,b[i].pv)||!same(a[i].house,b[i].house)||!same(a[i].grid,b[i].grid))return false;
        for(size_t k=0;k<3;k++)if(!same(a[i].phase[k],b[i].phase[k]))return false;
    }
    return true;
}
static energy_history_t h,saved;
static energy_display_hour_t cached[ENERGY_CHART_POINTS],full[ENERGY_CHART_POINTS];
static energy_history_view_cache_t cache;
static uint8_t record[ENERGY_HISTORY_RECORD_BYTES];

static void check(energy_history_span_t span)
{
    const size_t n_cached=energy_history_view_cached(&h,&cache,span,cached);
    const size_t n_full=energy_history_view(&h,span,full);
    assert(n_cached==n_full);
    if(n_full)assert(same_view(cached,full));
}
int main(void)
{
    energy_history_reset(&h);
    energy_history_view_cache_init(&cache);
    /* Nothing recorded: no points, nothing cached. */
    assert(energy_history_view_cached(&h,&cache,ENERGY_SPAN_1H,cached)==0&&cache.rebuilt==0);
    assert(energy_history_view_cached(NULL,&cache,ENERGY_SPAN_1H,cached)==0);
    assert(energy_history_view_cached(&h,NULL,ENERGY_SPAN_1H,cached)==0);
    assert(energy_history_view_cached(&h,&cache,ENERGY_SPAN_1H,NULL)==0);
    /* Same-slot updates recompute one bucket; a new slot, span, buffer or restart rebuilds all 48. */
    energy_display_data_t d=sample();
    uint64_t now=10u*75000u+1000u;
    energy_history_add(&h,now,&d);
    check(ENERGY_SPAN_24H);assert(cache.rebuilt==ENERGY_CHART_POINTS);
    energy_history_add(&h,now+1000u,&d);
    check(ENERGY_SPAN_24H);assert(cache.rebuilt==1);
    energy_history_add(&h,now+2000u,&d);
    check(ENERGY_SPAN_24H);assert(cache.rebuilt==1);
    energy_history_add(&h,now+75000u,&d);                       /* slot boundary: age groups slide */
    check(ENERGY_SPAN_24H);assert(cache.rebuilt==ENERGY_CHART_POINTS);
    check(ENERGY_SPAN_6H);assert(cache.rebuilt==ENERGY_CHART_POINTS);          /* span change */
    check(ENERGY_SPAN_6H);assert(cache.rebuilt==1);
    assert(energy_history_view_cached(&h,&cache,ENERGY_SPAN_6H,full)==ENERGY_CHART_POINTS&&cache.rebuilt==ENERGY_CHART_POINTS);
    check(ENERGY_SPAN_6H);assert(cache.rebuilt==ENERGY_CHART_POINTS);          /* other buffer, then back */
    /* Skipped updates (page hidden): many slots pass without a view, the next one rebuilds. */
    energy_history_add(&h,now+20u*75000u,&d);
    energy_history_add(&h,now+90u*75000u,&d);
    check(ENERGY_SPAN_6H);assert(cache.rebuilt==ENERGY_CHART_POINTS);
    /* Rebase (clock change), reset and restore each invalidate, even when the slot index is unchanged. */
    check(ENERGY_SPAN_1H);
    energy_history_rebase(&h,h.slot);
    check(ENERGY_SPAN_1H);assert(cache.rebuilt==ENERGY_CHART_POINTS);
    check(ENERGY_SPAN_1H);assert(cache.rebuilt==1);
    const uint64_t slot_before_reset=h.slot;
    energy_history_reset(&h);
    energy_history_rebase(&h,slot_before_reset);
    check(ENERGY_SPAN_1H);assert(cache.rebuilt==ENERGY_CHART_POINTS);          /* same slot, different history */
    /* Head index repeats after 1152 slots, the slot and revision do not. */
    energy_history_reset(&h);
    d=sample();energy_history_add(&h,0,&d);
    check(ENERGY_SPAN_24H);
    for(unsigned i=1;i<=ENERGY_HISTORY_SLOTS;i++){d=sample();energy_history_add(&h,(uint64_t)i*75000u,&d);}
    assert(h.head==0);
    check(ENERGY_SPAN_24H);assert(cache.rebuilt==ENERGY_CHART_POINTS);

    /* Randomized comparison against full recomputation over more than 50 h: every span, missing
     * channels, valid zero, signed export, gaps, large jumps, backward clock, restore and rebase. */
    energy_history_reset(&h);
    energy_history_view_cache_init(&cache);
    uint64_t t=1000u;
    unsigned same_slot_checks=0,rebuild_checks=0;
    uint64_t last_slot=UINT64_MAX;
    energy_history_span_t span=ENERGY_SPAN_24H;
    const energy_history_span_t spans[3]={ENERGY_SPAN_1H,ENERGY_SPAN_6H,ENERGY_SPAN_24H};
    for(unsigned step=0;step<200000u;step++){
        const uint32_t r=rnd()%1000u;
        if(r<900u)t+=1000u;                                            /* 1 Hz */
        else if(r<980u)t+=1000u*(2u+rnd()%600u);                       /* gaps */
        else if(r<990u)t+=75000u*(1u+rnd()%2000u);                     /* large jump, up to ~41 h */
        else if(r<997u)t=t>200000u?t-(rnd()%200000u):t;                /* clock corrected backwards */
        else{                                                          /* restore on a reset, rebased history */
            saved=h;
            const size_t n=energy_history_encode(&saved,record,sizeof record);
            if(n){
                const uint64_t slot=h.slot;
                energy_history_reset(&h);
                energy_history_rebase(&h,slot+(rnd()%3u));
                (void)energy_history_restore(&h,record,n);
            }
        }
        d=sample();
        energy_history_add(&h,t,&d);
        if(rnd()%7==0)span=spans[rnd()%3u];
        if(rnd()%5!=0){                                                /* some updates are skipped */
            const bool boundary=h.slot!=last_slot;
            check(span);
            if(!boundary&&cache.rebuilt==1)same_slot_checks++;
            else rebuild_checks++;
            last_slot=h.slot;
        }
    }
    assert(same_slot_checks>50000u&&rebuild_checks>1000u);
    return 0;
}
"""


class EnergyHistoryTests(unittest.TestCase):
    def test_rolling_history(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "test.c"
            exe = Path(tmp) / ("test.exe" if os.name == "nt" else "test")
            p.write_text(SOURCE, encoding="utf-8")
            cmd = shlex.split(os.environ.get("CC", "cc")) + [
                "-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic",
                "-I", str(MAIN), str(p), "-lm", "-o", str(exe)]
            subprocess.run(cmd, check=True)
            subprocess.run([str(exe)], check=True)


    def test_cached_view_matches_full_recomputation(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            test = path / "cache_test.c"
            test.write_text(CACHE_SOURCE)
            exe = path / ("cache_test.exe" if os.name == "nt" else "cache_test")
            cc = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run(cc + ["-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic", "-O1", "-UNDEBUG",
                "-I", str(MAIN), str(test), "-lm", "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    unittest.main()

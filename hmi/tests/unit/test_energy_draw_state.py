"""Field-by-field Energy draw state diff replaces the whole-state scratch copies (#122)."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

ENERGY = Path(__file__).resolve().parents[2] / "firmware/components/application/energy"

SOURCE = r"""
#include <assert.h>
#include <math.h>
#include <string.h>
#include "energy_draw_state.h"

static uint32_t rng=987654321u;
static uint32_t rnd(void){rng=rng*1664525u+1013904223u;return rng>>8;}

/* The previous implementation: byte comparisons of the whole state and of copies with the
 * pulse, ring and chart groups cleared. Reference for the decisions only. */
typedef struct { bool none,full,pulses,ring,chart_all; size_t first; } legacy_t;
static legacy_t legacy(const draw_state_t *old,const draw_state_t *now)
{
    legacy_t r={0};
    if(!memcmp(old,now,sizeof *now)){r.none=true;return r;}
    static draw_state_t a,b;
    a=*old;b=*now;
    a.spacing_pv=b.spacing_pv=a.spacing_grid=b.spacing_grid=0;
    a.spacing_battery=b.spacing_battery=a.spacing_house=b.spacing_house=0;
    a.segments=b.segments=0;
    memset(a.segment,0,sizeof a.segment);memset(b.segment,0,sizeof b.segment);
    a.step=b.step=a.amp_step=b.amp_step=0;
    a.history_points=b.history_points=0;
    memset(a.history,0,sizeof a.history);memset(b.history,0,sizeof b.history);
    if(memcmp(&a,&b,sizeof a)){r.full=true;return r;}
    r.pulses=old->spacing_pv!=now->spacing_pv||old->spacing_grid!=now->spacing_grid||
             old->spacing_battery!=now->spacing_battery||old->spacing_house!=now->spacing_house;
    r.ring=old->segments!=now->segments||memcmp(old->segment,now->segment,sizeof now->segment)!=0;
    if(old->step!=now->step||old->amp_step!=now->amp_step||old->history_points!=now->history_points)r.chart_all=true;
    else{
        size_t first=0;
        while(first<now->history_points&&!memcmp(&old->history[first],&now->history[first],sizeof now->history[first]))first++;
        r.first=first;
    }
    return r;
}
static energy_display_reading_t reading(void)
{
    switch(rnd()%6){
    case 0:return (energy_display_reading_t){ENERGY_DISPLAY_MISSING,NAN};
    case 1:return (energy_display_reading_t){ENERGY_DISPLAY_STALE,1.0};
    default:return (energy_display_reading_t){ENERGY_DISPLAY_VALID,(double)(rnd()%5)};
    }
}
static void mutate(draw_state_t *s)
{
    switch(rnd()%16){
    case 0:s->battery=!s->battery;break;
    case 1:s->solar=!s->solar;break;
    case 2:s->valid_pv=!s->valid_pv;break;
    case 3:s->status_grid=(uint8_t)(rnd()%5);break;
    case 4:s->flows.grid=(energy_flow_t)(rnd()%3);break;
    case 5:s->soc=(int)(rnd()%101);break;
    case 6:s->unit=(uint8_t)(rnd()%2);break;
    case 7:s->fuse_a=16u+rnd()%3u*9u;break;
    case 8:s->spacing_pv=rnd()%4u*20u;break;
    case 9:s->spacing_house=rnd()%4u*20u;break;
    case 10:{const size_t i=rnd()%ENERGY_DRAW_ROWS;s->segment[i]=(segment_t){(int32_t)(rnd()%360),(int32_t)(rnd()%360),rnd()%4u};
            s->segments=rnd()%(ENERGY_DRAW_ROWS+1);}break;
    case 11:s->step=(int32_t)(rnd()%4u)*1000;break;
    case 12:s->amp_step=(int32_t)(rnd()%3u)*5;break;
    case 13:s->history_points=ENERGY_CHART_POINTS-rnd()%3u;break;
    default:{const size_t i=rnd()%ENERGY_CHART_POINTS;s->history[i].grid=reading();s->history[i].phase[rnd()%3u]=reading();}break;
    }
}
/* Table of single changes and the damage group each one belongs to. */
enum { CASE_COUNT=14 };
static void apply(unsigned id,draw_state_t *s)
{
    switch(id){
    case 0:s->battery=true;break;
    case 1:s->solar=true;break;
    case 2:s->valid_house=true;break;
    case 3:s->status_battery=2;break;
    case 4:s->flows.house=ENERGY_FLOW_FROM_BUS;break;
    case 5:s->soc=55;break;
    case 6:s->unit=1;break;
    case 7:s->fuse_a=25;break;
    case 8:s->spacing_grid=40;break;
    case 9:s->segments=2;s->segment[1]=(segment_t){10,50,3};break;
    case 10:s->step=2000;break;
    case 11:s->amp_step=10;break;
    case 12:s->history_points=47;break;
    default:s->history[20].house=(energy_display_reading_t){ENERGY_DISPLAY_VALID,5.0};break;
    }
}
int main(void)
{
    static draw_state_t a,b;
    memset(&a,0,sizeof a);memset(&b,0,sizeof b);
    /* No visible change: no mask, so no invalidation. Equal NaN gaps and equal stale readings are equal. */
    assert(energy_draw_state_diff(&a,&b).mask==0);
    a.history[3].pv=b.history[3].pv=(energy_display_reading_t){ENERGY_DISPLAY_MISSING,NAN};
    assert(energy_draw_state_diff(&a,&b).mask==0);
    /* A different NaN payload or padding byte is not a visible change (byte comparison would say so). */
    uint64_t other=UINT64_C(0x7ff8000000000123);
    memcpy(&b.history[3].pv.watts,&other,sizeof other);
    assert(energy_draw_state_diff(&a,&b).mask==0);
    memset(&b,0,sizeof b);memset(&a,0,sizeof a);
    /* Only topology changes require the entire layout. */
    const uint32_t expected[]={ENERGY_DIFF_FULL,ENERGY_DIFF_FULL,
        ENERGY_DIFF_RING|ENERGY_DIFF_LEGEND,ENERGY_DIFF_BATTERY,ENERGY_DIFF_LOAD_PATH,
        ENERGY_DIFF_BATTERY,ENERGY_DIFF_CARD|ENERGY_DIFF_CHART_ALL,
        ENERGY_DIFF_CARD|ENERGY_DIFF_CHART_ALL};
    for(unsigned id=0;id<=7;id++){
        memset(&b,0,sizeof b);
        apply(id,&b);
        const energy_state_diff_t d=energy_draw_state_diff(&a,&b);
        assert(d.mask==expected[id]);
    }
    /* Pulse spacing, ring segments and chart changes stay partial. */
    memset(&b,0,sizeof b);apply(8,&b);
    assert(energy_draw_state_diff(&a,&b).mask==ENERGY_DIFF_PULSES);
    memset(&b,0,sizeof b);apply(9,&b);
    assert(energy_draw_state_diff(&a,&b).mask==ENERGY_DIFF_RING);
    for(unsigned id=10;id<=12;id++){
        memset(&b,0,sizeof b);apply(id,&b);
        assert(energy_draw_state_diff(&a,&b).mask==ENERGY_DIFF_CHART_ALL);
    }
    memset(&a,0,sizeof a);memset(&b,0,sizeof b);
    a.history_points=b.history_points=ENERGY_CHART_POINTS;
    apply(13,&b);
    energy_state_diff_t d=energy_draw_state_diff(&a,&b);
    assert(d.mask==ENERGY_DIFF_CHART_TAIL&&d.first_point==20);
    /* The chart tail only looks at the points in use: a change past history_points is invisible. */
    memset(&a,0,sizeof a);memset(&b,0,sizeof b);
    a.history_points=b.history_points=30;
    b.history[40].grid=(energy_display_reading_t){ENERGY_DISPLAY_VALID,1.0};
    assert(energy_draw_state_diff(&a,&b).mask==0);
    b.history[29].grid=(energy_display_reading_t){ENERGY_DISPLAY_VALID,1.0};
    d=energy_draw_state_diff(&a,&b);
    assert(d.mask==ENERGY_DIFF_CHART_TAIL&&d.first_point==29);
    /* Groups combine. */
    memset(&a,0,sizeof a);memset(&b,0,sizeof b);
    a.history_points=b.history_points=ENERGY_CHART_POINTS;
    apply(8,&b);apply(9,&b);apply(13,&b);
    assert(energy_draw_state_diff(&a,&b).mask==(ENERGY_DIFF_PULSES|ENERGY_DIFF_RING|ENERGY_DIFF_CHART_TAIL));
    /* Null arguments: nothing to compare. */
    assert(energy_draw_state_diff(NULL,&b).mask==0&&energy_draw_state_diff(&a,NULL).mask==0);

    /* Replay transitions against the previous classifier, checking each narrowed damage group. */
    memset(&a,0,sizeof a);
    for(size_t i=0;i<ENERGY_CHART_POINTS;i++)
        a.history[i].pv=a.history[i].house=a.history[i].grid=(energy_display_reading_t){ENERGY_DISPLAY_MISSING,NAN};
    a.history_points=ENERGY_CHART_POINTS;
    for(unsigned step=0;step<20000;step++){
        b=a;
        const unsigned n=1+rnd()%3;
        for(unsigned k=0;k<n;k++)mutate(&b);
        const legacy_t want=legacy(&a,&b);
        const energy_state_diff_t got=energy_draw_state_diff(&a,&b);
        if(want.none)assert(got.mask==0);
        else if(want.full){
            if(a.solar!=b.solar||a.battery!=b.battery)assert(got.mask==ENERGY_DIFF_FULL);
            else{
                assert(got.mask && !(got.mask&ENERGY_DIFF_FULL));
                if(a.valid_pv!=b.valid_pv)assert((got.mask&ENERGY_DIFF_PV)&&(got.mask&ENERGY_DIFF_LEGEND));
                if(a.status_grid!=b.status_grid)assert(got.mask&ENERGY_DIFF_GRID);
                if(a.soc!=b.soc)assert(got.mask&ENERGY_DIFF_BATTERY);
                if(a.flows.grid!=b.flows.grid)assert(got.mask&ENERGY_DIFF_GRID_PATH);
                if(a.unit!=b.unit||a.fuse_a!=b.fuse_a)
                    assert((got.mask&ENERGY_DIFF_CARD)&&(got.mask&ENERGY_DIFF_CHART_ALL));
            }
        }
        else{
            assert((got.mask&ENERGY_DIFF_FULL)==0);
            assert(((got.mask&ENERGY_DIFF_PULSES)!=0)==want.pulses);
            assert(((got.mask&ENERGY_DIFF_RING)!=0)==want.ring);
            assert(((got.mask&ENERGY_DIFF_CHART_ALL)!=0)==want.chart_all);
            if(!want.chart_all&&want.first<b.history_points)assert((got.mask&ENERGY_DIFF_CHART_TAIL)&&got.first_point==want.first);
            else assert(!(got.mask&ENERGY_DIFF_CHART_TAIL));
            assert(got.mask!=0||want.first>=b.history_points);
        }
        a=b;
    }
    return 0;
}
"""


class EnergyDrawStateTests(unittest.TestCase):
    def test_diff_matches_previous_decisions(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            test = path / "test.c"
            test.write_text(SOURCE)
            exe = path / ("test.exe" if os.name == "nt" else "test")
            cc = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run(cc + ["-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic", "-O1", "-UNDEBUG",
                "-I", str(ENERGY), str(test), "-lm", "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)

    def test_invalidate_changes_has_no_scratch_copies(self):
        source = (ENERGY / "energy_overview.c").read_text(encoding="utf-8")
        start = source.index("static void invalidate_changes(")
        body = source[start:source.index("\n}\n", start)]
        self.assertNotIn("draw_state_t a", body)
        self.assertNotIn("memcmp", body)
        self.assertIn("energy_draw_state_diff(", body)

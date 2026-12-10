"""Host tests for the Energy Overview V3 presentation rules."""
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
#include <string.h>
#include "energy_overview_model.h"
#include "energy_bench_scenarios.h"
#define V(w) {ENERGY_DISPLAY_VALID,(w)}
/* Chart point without phase currents. */
#define NO_PHASES {{ENERGY_DISPLAY_MISSING,0},{ENERGY_DISPLAY_MISSING,0},{ENERGY_DISPLAY_MISSING,0}}
#define Q(v) {ENERGY_DISPLAY_VALID,(v)}
static int same(const char *a,const char *b){return strcmp(a,b)==0;}
int main(void){
    char s[64];
    energy_footer_text_t ft;
    energy_display_data_t d={0};

    /* Safe defaults: nothing flows, battery hidden, counters unknown. */
    energy_flows_t f=energy_flows(&d);
    assert(f.pv==ENERGY_FLOW_IDLE&&f.grid==ENERGY_FLOW_IDLE&&
           f.battery==ENERGY_FLOW_IDLE&&f.house==ENERGY_FLOW_IDLE);
    f=energy_flows(NULL);
    assert(f.grid==ENERGY_FLOW_IDLE);
    assert(!d.battery_installed);
    assert(!energy_any_power_available(&d));
    assert(!energy_any_power_available(NULL));
    assert(energy_bound_power((energy_display_reading_t)V(2000),false).state==ENERGY_DISPLAY_MISSING);
    assert(energy_bound_power((energy_display_reading_t)V(0),true).state==ENERGY_DISPLAY_VALID);
    d.battery=(energy_display_reading_t)V(1000);
    assert(!energy_any_power_available(&d));
    d.battery_installed=true;
    assert(energy_any_power_available(&d));
    d.battery_installed=false;
    d.pv=(energy_display_reading_t)V(0);
    assert(energy_any_power_available(&d)); /* real zero is data */
    d.pv=(energy_display_reading_t){ENERGY_DISPLAY_STALE,1000};
    d.grid=(energy_display_reading_t){ENERGY_DISPLAY_INVALID,2000};
    assert(!energy_any_power_available(&d));
    d.house=(energy_display_reading_t)V(2500);
    assert(energy_any_power_available(&d));
    d.house=(energy_display_reading_t){ENERGY_DISPLAY_MISSING,NAN};
    energy_format_footer(&ft,&d);
    assert(same(ft.pv,"PV TODAY" ENERGY_BULLET "-- kWh"));
    assert(same(ft.house,"HOUSE TODAY" ENERGY_BULLET "-- kWh"));
    assert(same(ft.tariff,"VT -- / NT -- kWh"));
    assert(energy_battery_soc(&d)==-1);

    /* Pulse travels along the orthogonal path, never teleports across a corner.
       Points are ordered from node to junction. */
    const energy_flow_point_t path[]={{10,20},{30,20},{30,40}};
    energy_flow_point_t point={0,0};
    assert(!energy_flow_pulse_point(path,3,ENERGY_FLOW_IDLE,5,&point));
    assert(!energy_flow_pulse_point(path,1,ENERGY_FLOW_TO_BUS,5,&point));
    assert(!energy_flow_pulse_point(NULL,3,ENERGY_FLOW_TO_BUS,5,&point));
    assert(!energy_flow_pulse_point(path,3,ENERGY_FLOW_TO_BUS,5,NULL));
    assert(energy_flow_pulse_point(path,3,ENERGY_FLOW_TO_BUS,5,&point)&&point.x==15&&point.y==20);
    assert(energy_flow_pulse_point(path,3,ENERGY_FLOW_TO_BUS,25,&point)&&point.x==30&&point.y==25);
    assert(energy_flow_pulse_point(path,3,ENERGY_FLOW_FROM_BUS,5,&point)&&point.x==30&&point.y==35);
    assert(energy_flow_pulse_point(path,3,ENERGY_FLOW_FROM_BUS,25,&point)&&point.x==25&&point.y==20);
    assert(energy_flow_pulse_point(path,3,ENERGY_FLOW_TO_BUS,45,&point)&&point.x==15&&point.y==20);
    const energy_flow_point_t reverse[]={{30,40},{30,20},{10,20}};
    assert(energy_flow_pulse_point(reverse,3,ENERGY_FLOW_TO_BUS,25,&point)&&point.x==25&&point.y==20);
    const energy_flow_point_t zero[]={{1,1},{1,1}};
    assert(!energy_flow_pulse_point(zero,2,ENERGY_FLOW_TO_BUS,0,&point));
    const energy_flow_point_t duplicate[]={{10,20},{10,20},{30,20}};
    assert(energy_flow_pulse_point(duplicate,3,ENERGY_FLOW_TO_BUS,0,&point)&&point.x==10&&point.y==20);
    const energy_flow_point_t diagonal[]={{1,1},{2,2}};
    assert(!energy_flow_pulse_point(diagonal,2,ENERGY_FLOW_TO_BUS,0,&point));
    assert(energy_flow_path_length(path,3)==40 && energy_flow_path_length(duplicate,3)==20);
    assert(energy_flow_path_length(diagonal,2)==0 && energy_flow_path_length(NULL,3)==0 &&
           energy_flow_path_length(path,1)==0);

    /* Pulse density shows power: constant speed, spacing inversely proportional
       to power, the configured grid limit at the minimum spacing. */
    assert(energy_pulse_spacing(13200.0,13200.0)==ENERGY_PULSE_MIN_SPACING);
    assert(energy_pulse_spacing(-13200.0,13200.0)==ENERGY_PULSE_MIN_SPACING);  /* direction is the arrow */
    assert(energy_pulse_spacing(6600.0,13200.0)==2*ENERGY_PULSE_MIN_SPACING);
    assert(energy_pulse_spacing(30000.0,13200.0)==ENERGY_PULSE_MIN_SPACING);   /* above the limit */
    assert(energy_pulse_spacing(10.0,13200.0)==ENERGY_PULSE_MAX_SPACING);      /* small flow stays visible */
    assert(energy_pulse_spacing(0.0,13200.0)==0);                              /* valid zero: no pulses */
    assert(energy_pulse_spacing(NAN,13200.0)==0 && energy_pulse_spacing(INFINITY,13200.0)==0);
    assert(energy_pulse_spacing(1000.0,0.0)==0 && energy_pulse_spacing(1000.0,-1.0)==0 &&
           energy_pulse_spacing(1000.0,NAN)==0);
    /* Two 5 kW sources merging: the 10 kW house link carries twice the pulses. */
    assert(energy_pulse_spacing(5000.0,10000.0)==2*energy_pulse_spacing(10000.0,10000.0));

    /* Node power formatting: one decimal, signs, zero and invalid. */
    energy_format_node_power(s,sizeof s,d.pv,false);
    assert(same(s,"-- kW"));
    energy_format_node_power(s,sizeof s,(energy_display_reading_t)V(5000),false);
    assert(same(s,"5.0 kW"));
    energy_format_node_power(s,sizeof s,(energy_display_reading_t)V(700),true);
    assert(same(s,"+0.7 kW"));
    energy_format_node_power(s,sizeof s,(energy_display_reading_t)V(-1000),true);
    assert(same(s,"-1.0 kW"));
    energy_format_node_power(s,sizeof s,(energy_display_reading_t)V(-49),true);
    assert(same(s,"0.0 kW"));
    energy_format_node_power(s,sizeof s,(energy_display_reading_t)V(0),true);
    assert(same(s,"0.0 kW"));
    energy_format_node_power(s,sizeof s,(energy_display_reading_t){ENERGY_DISPLAY_VALID,NAN},true);
    assert(same(s,"-- kW"));

    /* Flow directions with the 50 W threshold on both signs. */
    d.pv=(energy_display_reading_t)V(5000);
    d.grid=(energy_display_reading_t)V(-1000);
    d.house=(energy_display_reading_t)V(2500);
    d.battery=(energy_display_reading_t)V(-1500);
    f=energy_flows(&d);
    assert(f.pv==ENERGY_FLOW_TO_BUS&&f.grid==ENERGY_FLOW_FROM_BUS&&f.house==ENERGY_FLOW_FROM_BUS);
    assert(f.battery==ENERGY_FLOW_IDLE);          /* not installed */
    d.battery_installed=true;
    f=energy_flows(&d);
    assert(f.battery==ENERGY_FLOW_FROM_BUS);
    d.battery.watts=1800;d.grid.watts=700;d.pv.watts=0;
    f=energy_flows(&d);
    assert(f.battery==ENERGY_FLOW_TO_BUS&&f.grid==ENERGY_FLOW_TO_BUS&&f.pv==ENERGY_FLOW_IDLE);
    d.grid.watts=49;d.pv.watts=-200;d.house.watts=-100;
    f=energy_flows(&d);
    assert(f.grid==ENERGY_FLOW_IDLE&&f.pv==ENERGY_FLOW_IDLE&&f.house==ENERGY_FLOW_IDLE);
    d.grid.watts=-50;
    assert(energy_flows(&d).grid==ENERGY_FLOW_FROM_BUS);
    d.grid.state=ENERGY_DISPLAY_STALE;
    assert(energy_flows(&d).grid==ENERGY_FLOW_IDLE);

    /* Captions name the direction or the data state. */
    energy_format_caption(s,sizeof s,"GRID",d.grid,energy_signed_flow(d.grid),true);
    assert(same(s,"GRID" ENERGY_BULLET "OFFLINE"));
    d.grid=(energy_display_reading_t)V(-2500);
    energy_format_caption(s,sizeof s,"GRID",d.grid,energy_signed_flow(d.grid),true);
    assert(same(s,"GRID" ENERGY_BULLET "EXPORT"));
    d.grid.watts=700;
    energy_format_caption(s,sizeof s,"GRID",d.grid,energy_signed_flow(d.grid),true);
    assert(same(s,"GRID" ENERGY_BULLET "IMPORT"));
    d.grid.watts=0;
    energy_format_caption(s,sizeof s,"GRID",d.grid,energy_signed_flow(d.grid),true);
    assert(same(s,"GRID"));
    energy_format_caption(s,sizeof s,"SOLAR",(energy_display_reading_t)V(10),ENERGY_FLOW_IDLE,false);
    assert(same(s,"SOLAR"));
    energy_format_caption(s,sizeof s,"SOLAR",(energy_display_reading_t){ENERGY_DISPLAY_MISSING,0},
                          ENERGY_FLOW_IDLE,false);
    assert(same(s,"SOLAR" ENERGY_BULLET "NO DATA"));
    energy_format_caption(s,sizeof s,"SOLAR",(energy_display_reading_t){ENERGY_DISPLAY_INVALID,0},
                          ENERGY_FLOW_IDLE,false);
    assert(same(s,"SOLAR" ENERGY_BULLET "INVALID"));

    /* Battery state and state of charge. */
    d.battery=(energy_display_reading_t)V(-1500);
    assert(same(energy_battery_state(&d),"CHARGING"));
    d.battery.watts=1800;
    assert(same(energy_battery_state(&d),"DISCHARGING"));
    d.battery.watts=0;
    assert(same(energy_battery_state(&d),"IDLE"));
    d.battery.state=ENERGY_DISPLAY_STALE;
    assert(same(energy_battery_state(&d),"OFFLINE"));
    d.battery_soc=(energy_display_quantity_t)Q(72.4);
    assert(energy_battery_soc(&d)==72);
    d.battery_soc.value=0;
    assert(energy_battery_soc(&d)==0);
    d.battery_soc.value=100.4;
    assert(energy_battery_soc(&d)==-1);
    d.battery_soc.value=-1;
    assert(energy_battery_soc(&d)==-1);
    d.battery_soc=(energy_display_quantity_t){ENERGY_DISPLAY_STALE,50};
    assert(energy_battery_soc(&d)==-1);

    /* Battery node setting (HMI-ENG-013/015): disabled hides the node and
       ignores its data; enabled without battery data is shown as missing,
       never as zero; enabled with data keeps it unchanged. */
    energy_display_data_t bat={0};
    bat.battery_installed=true;
    bat.battery=(energy_display_reading_t)V(-1500);
    bat.battery_soc=(energy_display_quantity_t)Q(72);
    energy_display_data_t shown=energy_apply_battery_setting(&bat,false);
    assert(!shown.battery_installed && shown.battery.state==ENERGY_DISPLAY_MISSING);
    assert(energy_flows(&shown).battery==ENERGY_FLOW_IDLE);
    shown=energy_apply_battery_setting(&bat,true);
    assert(shown.battery_installed && shown.battery.watts==-1500 && energy_battery_soc(&shown)==72);
    bat.battery_installed=false;
    shown=energy_apply_battery_setting(&bat,true);
    assert(shown.battery_installed && shown.battery.state==ENERGY_DISPLAY_MISSING);
    assert(energy_battery_soc(&shown)==-1 && same(energy_battery_state(&shown),"NO DATA"));
    assert(energy_flows(&shown).battery==ENERGY_FLOW_IDLE);
    assert(!energy_any_power_available(&shown));

    /* Solar node setting: shown keeps the data unchanged; hidden drops the PV
       reading, its day counter and its history (also from the chart scale),
       without touching the caller's borrowed history. */
    energy_display_hour_t src_hist[2]={{V(9000),V(1000),V(-500),NO_PHASES},{V(8000),V(1200),V(300),NO_PHASES}};
    energy_display_hour_t pv_free[ENERGY_CHART_POINTS];
    energy_display_data_t sol={0};
    sol.pv=(energy_display_reading_t)V(4000);
    sol.pv_today=(energy_display_quantity_t)Q(18.6);
    sol.history=src_hist;
    sol.history_count=2;
    shown=energy_apply_solar_setting(&sol,true,pv_free);
    assert(shown.pv.watts==4000 && shown.history==src_hist && energy_chart_step(&shown)==5000);
    shown=energy_apply_solar_setting(&sol,false,pv_free);
    assert(shown.pv.state==ENERGY_DISPLAY_MISSING && !energy_quantity_valid(shown.pv_today));
    assert(shown.history==pv_free && shown.history_count==2);
    assert(!energy_display_valid(shown.history[0].pv) && !energy_display_valid(shown.history[1].pv));
    assert(shown.history[1].house.watts==1200 && shown.history[0].grid.watts==-500);
    assert(energy_display_valid(src_hist[0].pv));          /* input untouched */
    assert(energy_chart_step(&shown)==1000);               /* house/grid only */
    assert(energy_flows(&shown).pv==ENERGY_FLOW_IDLE && !energy_any_power_available(&shown));
    sol.history=NULL;
    shown=energy_apply_solar_setting(&sol,false,pv_free);
    assert(!shown.history && shown.pv.state==ENERGY_DISPLAY_MISSING);

    /* Source status: configured-but-never-received, online, offline (was
       received, now expired or disconnected) and invalid look different. */
    const energy_display_reading_t online=V(1200),valid_zero=V(0),nan_valid={ENERGY_DISPLAY_VALID,NAN},
        stale={ENERGY_DISPLAY_STALE,NAN},missing={ENERGY_DISPLAY_MISSING,NAN},
        invalid={ENERGY_DISPLAY_INVALID,NAN};
    assert(energy_source_status(false,online)==ENERGY_SOURCE_NOT_SET);
    assert(energy_source_status(false,missing)==ENERGY_SOURCE_NOT_SET);
    assert(energy_source_status(true,missing)==ENERGY_SOURCE_NO_DATA);
    assert(energy_source_status(true,online)==ENERGY_SOURCE_ONLINE);
    assert(energy_source_status(true,valid_zero)==ENERGY_SOURCE_ONLINE);     /* valid zero */
    assert(energy_source_status(true,stale)==ENERGY_SOURCE_OFFLINE);
    assert(energy_source_status(true,invalid)==ENERGY_SOURCE_INVALID);
    assert(energy_source_status(true,nan_valid)==ENERGY_SOURCE_INVALID);
    assert(same(energy_source_word(ENERGY_SOURCE_NOT_SET),"NOT SET"));
    assert(same(energy_source_word(ENERGY_SOURCE_NO_DATA),"NO DATA"));
    assert(same(energy_source_word(ENERGY_SOURCE_OFFLINE),"OFFLINE"));
    assert(same(energy_source_word(ENERGY_SOURCE_INVALID),"INVALID"));
    assert(same(energy_source_word(ENERGY_SOURCE_ONLINE),""));

    /* Footer counters: valid zero is shown, negative and NaN are not. */
    d.pv_today=(energy_display_quantity_t)Q(18.6);
    d.house_today=(energy_display_quantity_t)Q(0);
    d.tariff_high=(energy_display_quantity_t)Q(12.4);
    d.tariff_low=(energy_display_quantity_t)Q(-1);
    energy_format_footer(&ft,&d);
    assert(same(ft.pv,"PV TODAY" ENERGY_BULLET "18.6 kWh"));
    assert(same(ft.house,"HOUSE TODAY" ENERGY_BULLET "0.0 kWh"));
    assert(same(ft.tariff,"VT 12.4 / NT -- kWh"));
    d.tariff_low=(energy_display_quantity_t){ENERGY_DISPLAY_VALID,NAN};
    energy_format_kwh(s,sizeof s,d.tariff_low);
    assert(same(s,"--"));

    /* Chart scale: 1/2/4/5 x 10^n W steps; positive values use two steps. */
    energy_display_data_t c={0};
    assert(energy_chart_step(&c)==1000);
    assert(energy_chart_step(NULL)==1000);
    energy_display_hour_t hist[3]={
        {V(6200),V(3500),V(-3800),NO_PHASES},{V(0),V(1000),V(0),NO_PHASES},
        {{ENERGY_DISPLAY_MISSING,0},{ENERGY_DISPLAY_STALE,9e5},V(100),NO_PHASES}
    };
    c.history=hist;c.history_count=3;
    assert(energy_chart_step(&c)==4000);
    hist[0].grid.watts=-4100;
    assert(energy_chart_step(&c)==5000);
    hist[0].grid.watts=-5100;
    assert(energy_chart_step(&c)==10000);
    hist[0].pv.watts=1999000;
    assert(energy_chart_step(&c)==1000000);
    hist[0].grid.watts=-1999000;
    assert(energy_chart_step(&c)==2000000);
    assert(energy_chart_y(8000,4000,330,108)==330);
    assert(energy_chart_y(0,4000,330,108)==402);
    assert(energy_chart_y(-4000,4000,330,108)==438);
    assert(energy_chart_y(1e9,4000,330,108)==330);
    assert(energy_chart_y(-1e9,4000,330,108)==438);
    assert(energy_chart_y(0,0,0,30)==20);
    assert(energy_chart_x(0,24,52,720)==52);
    assert(energy_chart_x(23,24,52,720)==772);
    assert(energy_chart_x(5,1,52,720)==52);
    assert(energy_chart_x(47,48,52,720)==772);
    /* Chart time base: 24 h by default (zero value), a tap cycles 1 h, 6 h, 24 h. */
    assert(!strcmp(energy_span_title((energy_history_span_t)0),"LAST 24 HOURS"));
    assert(!strcmp(energy_span_title(ENERGY_SPAN_1H),"LAST HOUR"));
    assert(!strcmp(energy_span_title(ENERGY_SPAN_6H),"LAST 6 HOURS"));
    assert(!strcmp(energy_span_label(ENERGY_SPAN_24H,0),"-24h") && !strcmp(energy_span_label(ENERGY_SPAN_24H,4),"Now"));
    assert(!strcmp(energy_span_label(ENERGY_SPAN_1H,0),"-60m") && !strcmp(energy_span_label(ENERGY_SPAN_1H,3),"-15m"));
    assert(!strcmp(energy_span_label(ENERGY_SPAN_6H,1),"-4.5h") && !strcmp(energy_span_label(ENERGY_SPAN_6H,4),"Now"));
    assert(!strcmp(energy_span_label(ENERGY_SPAN_6H,5),""));
    assert(energy_span_next(ENERGY_SPAN_1H)==ENERGY_SPAN_6H && energy_span_next(ENERGY_SPAN_6H)==ENERGY_SPAN_24H);
    assert(energy_span_next(ENERGY_SPAN_24H)==ENERGY_SPAN_1H && energy_span_next((energy_history_span_t)99)==ENERGY_SPAN_1H);

    /* Consumer colors follow list position; "Other" is neutral grey. */
    assert(energy_consumer_slot_color(0,"Heat pump")==0x49BDE9);
    assert(energy_consumer_slot_color(1,"Dishwasher")==0xC295ED);
    assert(energy_consumer_slot_color(4,"Other")==ENERGY_OTHER_COLOR);
    assert(energy_consumer_slot_color(5,NULL)==0x49BDE9);
    assert(energy_consumer_slot_color(4,"Others")!=ENERGY_OTHER_COLOR);

    /* Consumer list: highest valid power first, unavailable readings after
       the valid ones in their original order, the residual Other last. */
    {
        const energy_display_consumer_t in[]={
            {"Other",V(900)},{"Fridge",V(250)},{"Oven",{ENERGY_DISPLAY_STALE,5000}},
            {"Heat pump",V(1000)},{"Dryer",V(250)},{"Pump",{ENERGY_DISPLAY_MISSING,0}},
            {"Idle",V(0)},{"Washer",V(620)}};
        energy_display_data_t c={0};
        c.consumers=in;c.consumer_count=8;
        energy_display_consumer_t out[8];
        assert(energy_consumers_by_power(&c,out,8)==8);
        const char *const want[]={"Heat pump","Washer","Fridge","Dryer","Idle","Oven","Pump","Other"};
        for(size_t i=0;i<8;i++)assert(same(out[i].name,want[i]));
        assert(out[0].power.watts==1000 && out[5].power.state==ENERGY_DISPLAY_STALE);
        /* Bounded by the output: the largest ones are kept, Other still last. */
        assert(energy_consumers_by_power(&c,out,3)==3);
        assert(same(out[0].name,"Heat pump") && same(out[1].name,"Washer") && same(out[2].name,"Other"));
        assert(energy_consumers_by_power(&c,out,0)==0 && energy_consumers_by_power(NULL,out,8)==0);
        c.consumers=NULL;
        assert(energy_consumers_by_power(&c,out,8)==0);
        energy_bench_scenario(0,&c);
        assert(energy_consumers_by_power(&c,out,8)==c.consumer_count);
        for(size_t i=1;i+1<c.consumer_count;i++)assert(out[i-1].power.watts>=out[i].power.watts);
    }
    /* An empty consumer card says why (#104). */
    assert(!strcmp(energy_consumers_empty_text(ENERGY_DISPLAY_MISSING),"No consumer data"));
    assert(!strcmp(energy_consumers_empty_text(ENERGY_DISPLAY_VALID),"No consumer data"));
    assert(!strcmp(energy_consumers_empty_text(ENERGY_DISPLAY_STALE),"Consumer data stale"));
    assert(!strcmp(energy_consumers_empty_text(ENERGY_DISPLAY_INVALID),"Consumer data invalid"));

    /* Ring segments only for a verified breakdown; gaps and tiny shares. */
    energy_display_consumer_t k[]={{"A",V(1000)},{"B",{ENERGY_DISPLAY_STALE,0}},
                                   {"C",V(500)},{"D",V(1)}};
    energy_display_data_t r={.house=V(2000),.consumers=k,.consumer_count=4};
    double a=0,b=0;
    assert(!energy_ring_segment(&r,0,0,&a,&b));
    r.consumer_boundaries_verified=true;
    assert(energy_ring_segment(&r,0,4,&a,&b)&&a==0&&b==176);
    assert(!energy_ring_segment(&r,1,4,&a,&b));
    assert(energy_ring_segment(&r,2,4,&a,&b)&&a==180&&b==266);
    assert(!energy_ring_segment(&r,3,4,&a,&b));
    assert(!energy_ring_segment(&r,4,4,&a,&b));

    /* Bench scenarios reproduce the design states, all marked simulated. */
    for(unsigned i=0;i<ENERGY_BENCH_SCENARIO_COUNT;i++){
        energy_bench_scenario(i,&d);
        assert(d.simulated&&d.history_count==ENERGY_HISTORY_HOURS);
    }
    energy_bench_scenario(0,&d);
    assert(d.battery_installed&&energy_battery_soc(&d)==72);
    assert(same(energy_battery_state(&d),"CHARGING"));
    assert(fabs(d.pv.watts+d.grid.watts+d.battery.watts-d.house.watts)<1e-9);
    assert(energy_breakdown_available(&d)&&d.consumer_count==5);
    energy_bench_scenario(1,&d);
    assert(!d.battery_installed&&energy_grid_direction(d.grid)==ENERGY_DIR_EXPORT);
    assert(fabs(d.pv.watts+d.grid.watts-d.house.watts)<1e-9);
    energy_bench_scenario(2,&d);
    assert(d.battery_installed&&same(energy_battery_state(&d),"DISCHARGING"));
    assert(energy_grid_direction(d.grid)==ENERGY_DIR_IMPORT&&energy_flows(&d).pv==ENERGY_FLOW_IDLE);
    assert(fabs(d.pv.watts+d.grid.watts+d.battery.watts-d.house.watts)<1e-9);
    return 0;
}
"""


class EnergyOverviewModelTests(unittest.TestCase):
    def test_presentation_rules(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "test.c"
            exe = Path(tmp) / ("test.exe" if os.name == "nt" else "test")
            p.write_text(SOURCE, encoding="utf-8")
            cmd = shlex.split(os.environ.get("CC", "cc")) + [
                "-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic",
                "-I", str(MAIN), str(p), str(MAIN / "energy_bench_scenarios.c"),
                "-lm", "-o", str(exe)]
            subprocess.run(cmd, check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    unittest.main()

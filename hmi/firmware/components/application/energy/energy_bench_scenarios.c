#include "energy_bench_scenarios.h"

/* Synthetic demonstration data for the isolated bench build only. Values
 * reproduce the Energy Overview V3 design snapshots; they are never shown
 * by a production build. */
#define V(w) {ENERGY_DISPLAY_VALID,(w)}
#define Q(v) {ENERGY_DISPLAY_VALID,(v)}
#define M {ENERGY_DISPLAY_MISSING,0}
/* Hourly W from the design chart; the house load split 40/25/35 % over
 * L1..L3 as current at 230 V. */
#define H(p,h,g) {V(p),V(h),V(g),{V((h)*0.40/230.0),V((h)*0.25/230.0),V((h)*0.35/230.0)}}
#define GAP {M,M,M,{M,M,M}}
/* Hourly W from the design chart, oldest first. */
static const energy_display_hour_t design_history[ENERGY_HISTORY_HOURS]={
    H(4000,2100,-400),H(2800,2800,0),H(1400,3700,2300),H(300,3100,2800),
    H(0,2400,1700),H(0,2000,1300),H(0,1500,800),H(0,1200,500),
    H(0,1100,400),H(0,1400,700),H(0,1200,500),H(0,1300,600),
    H(0,1600,900),H(0,2500,1800),H(0,3100,2400),H(0,2600,1900),
    H(400,2000,1600),H(1200,2400,1200),H(2600,2100,-500),H(4100,2800,200),
    H(5500,3500,-500),H(6200,2400,-2300),H(5700,2200,-2000),H(5000,2500,-1000)
};
/* The fault case keeps a missing hour to show gap handling. */
static const energy_display_hour_t gap_history[ENERGY_HISTORY_HOURS]={
    H(0,1200,1200),H(0,1100,1100),H(0,900,900),H(0,850,850),
    H(0,800,800),H(100,950,850),H(500,1800,1300),H(1500,2100,600),
    H(2800,1600,-1200),GAP,H(4500,2100,-2400),H(5600,2500,-3100),
    H(6000,3200,-2800),H(5700,2900,-2800),H(4200,2500,-1700),H(3000,3500,500),
    H(1800,4200,2400),H(600,2800,2200),H(100,1800,1700),H(0,2600,2600),
    H(0,1900,1900),H(0,1500,1500),H(0,1250,1250),H(0,1100,1100)
};
static const energy_display_consumer_t design_consumers[]={
    {"Heat pump",V(1000)},{"Dishwasher",V(620)},{"Washing machine",V(500)},
    {"Refrigerators",V(250)},{"Other",V(120)}
};
void energy_bench_scenario(unsigned index,energy_display_data_t *out)
{
    *out=(energy_display_data_t){
        .simulated=true,.consumer_boundaries_verified=true,
        .history=design_history,.history_count=ENERGY_HISTORY_HOURS,
        .consumers=design_consumers,
        .consumer_count=sizeof design_consumers/sizeof design_consumers[0],
        .house=V(2500),.battery_soc=Q(72),
        .pv_today=Q(18.6),.house_today=Q(24.1),.tariff_high=Q(12.4),.tariff_low=Q(8.7)
    };
    switch(index%ENERGY_BENCH_SCENARIO_COUNT){
    case 0: /* Charging: 5.0 - 1.0 - 1.5 = 2.5 kW; phase currents only */
        out->phase_current[0]=(energy_display_reading_t)V(5.0);
        out->phase_current[1]=(energy_display_reading_t)V(2.4);
        out->phase_current[2]=(energy_display_reading_t)V(3.5);
        out->battery_installed=true;
        out->pv=(energy_display_reading_t)V(5000);
        out->grid=(energy_display_reading_t)V(-1000);
        out->battery=(energy_display_reading_t)V(-1500);
        break;
    case 1: /* Grid export, no battery: 5.0 - 2.5 = 2.5 kW; current and power */
        out->phase_current[0]=(energy_display_reading_t)V(4.3);
        out->phase_current[1]=(energy_display_reading_t)V(3.1);
        out->phase_current[2]=(energy_display_reading_t)V(3.5);
        out->phase_power[0]=(energy_display_reading_t)V(990);
        out->phase_power[1]=(energy_display_reading_t)V(700);
        out->phase_power[2]=(energy_display_reading_t)V(810);
        out->pv=(energy_display_reading_t)V(5000);
        out->grid=(energy_display_reading_t)V(-2500);
        break;
    case 2: /* Night: 0.0 + 0.7 + 1.8 = 2.5 kW; most of it on L3 */
        out->phase_current[0]=(energy_display_reading_t)V(2.0);
        out->phase_current[1]=(energy_display_reading_t)V(1.5);
        out->phase_current[2]=(energy_display_reading_t)V(7.4);
        out->phase_power[0]=(energy_display_reading_t)V(460);
        out->phase_power[1]=(energy_display_reading_t)V(345);
        out->phase_power[2]=(energy_display_reading_t)V(1700);
        out->battery_installed=true;
        out->pv=(energy_display_reading_t)V(0);
        out->grid=(energy_display_reading_t)V(700);
        out->battery=(energy_display_reading_t)V(1800);
        break;
    default: /* Missing, stale and invalid data */
        out->history=gap_history;
        out->consumers=NULL;
        out->consumer_count=0;
        out->house=(energy_display_reading_t)M;
        out->pv=(energy_display_reading_t){ENERGY_DISPLAY_STALE,1800};
        out->grid=(energy_display_reading_t){ENERGY_DISPLAY_INVALID,0};
        out->battery_soc=(energy_display_quantity_t)M;
        out->pv_today=(energy_display_quantity_t)M;
        out->house_today=(energy_display_quantity_t){ENERGY_DISPLAY_STALE,24.1};
        out->tariff_high=(energy_display_quantity_t)M;
        out->tariff_low=(energy_display_quantity_t)M;
        /* L1 stale, L2 at 82 % of a 25 A fuse, L3 invalid. */
        out->phase_current[0]=(energy_display_reading_t){ENERGY_DISPLAY_STALE,9.0};
        out->phase_current[1]=(energy_display_reading_t)V(20.5);
        out->phase_current[2]=(energy_display_reading_t){ENERGY_DISPLAY_INVALID,0};
        break;
    }
}
#undef V
#undef Q
#undef M
#undef H
#undef GAP

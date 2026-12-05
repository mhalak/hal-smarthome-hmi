#include "energy_bench_scenarios.h"

#define V(w) {ENERGY_DISPLAY_VALID,(w)}
#define M {ENERGY_DISPLAY_MISSING,0}
#define H(p,h,g) {V(p),V(h),V(g)}
static const energy_display_hour_t example_history[ENERGY_HISTORY_HOURS]={
    H(0,1200,1200),H(0,1100,1100),H(0,900,900),H(0,850,850),
    H(0,800,800),H(100,950,850),H(500,1800,1300),H(1500,2100,600),
    H(2800,1600,-1200),{M,M,M},H(4500,2100,-2400),H(5600,2500,-3100),
    H(6000,3200,-2800),H(5700,2900,-2800),H(4200,2500,-1700),H(3000,3500,500),
    H(1800,4200,2400),H(600,2800,2200),H(100,1800,1700),H(0,2600,2600),
    H(0,1900,1900),H(0,1500,1500),H(0,1250,1250),H(0,1100,1100)
};
static const energy_display_consumer_t import_consumers[]={
    {"Heat pump",V(1200)},{"EV charger",V(1800)},{"Refrigerator",V(80)},
    {"Ventilation",M}
};
static const energy_display_consumer_t export_consumers[]={
    {"Heat pump",V(650)},{"Refrigerator",V(100)}
};
void energy_bench_scenario(unsigned index,energy_display_data_t *out)
{
    *out=(energy_display_data_t){
        .simulated=true,.consumer_boundaries_verified=true,.history=example_history,.history_count=ENERGY_HISTORY_HOURS
    };
    switch(index%ENERGY_BENCH_SCENARIO_COUNT){
    case 0:
        out->pv=(energy_display_reading_t)V(1800);
        out->house=(energy_display_reading_t)V(4300);
        out->grid=(energy_display_reading_t)V(2500);
        out->consumers=import_consumers;
        out->consumer_count=sizeof import_consumers/sizeof import_consumers[0];
        break;
    case 1:
        out->pv=(energy_display_reading_t)V(5200);
        out->house=(energy_display_reading_t)V(2200);
        out->grid=(energy_display_reading_t)V(-3000);
        out->consumers=export_consumers;
        out->consumer_count=sizeof export_consumers/sizeof export_consumers[0];
        break;
    case 2:
        out->pv=(energy_display_reading_t)V(1200);
        out->house=(energy_display_reading_t)V(1200);
        out->grid=(energy_display_reading_t)V(0);
        break;
    default:
        out->pv=(energy_display_reading_t){ENERGY_DISPLAY_STALE,1800};
        out->grid=(energy_display_reading_t){ENERGY_DISPLAY_INVALID,0};
        break;
    }
}
#undef V
#undef M
#undef H

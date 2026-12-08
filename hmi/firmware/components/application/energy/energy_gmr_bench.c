#include "energy_gmr_bench.h"
#include "energy_bench_scenarios.h"
#include "gmr_management.h"
#include "gmr_registry.h"
#include <string.h>

static const char *const ids[]={"pv_power","grid_power","house_power"};

gmr_result_t energy_gmr_bench_register(gmr_t *r)
{
    if(!r)return GMR_BAD_ARGUMENT;
    gmr_versions_t v;
    if(gmr_versions(r,&v)!=GMR_OK||v.count)return GMR_CONFLICT;
    if(v.capacity<3)return GMR_CAPACITY;
    for(size_t i=0;i<3;i++){
        gmr_descriptor_t d={0};
        d.handle=(gmr_handle_t)(i+1);d.type=GMR_F64;
        strcpy(d.name,"energy.");strcat(d.name,ids[i]);
        strcpy(d.display_name,ids[i]);strcpy(d.group,"energy");strcpy(d.owner,"simulator");strcpy(d.unit,"W");
        d.read_mask=GMR_LOCAL|GMR_SYSTEM;d.write_mask=GMR_SIMULATOR;
        d.range_enabled=true;d.min=i==1?-1000000.0:0;d.max=1000000.0;
        gmr_handle_t h=0;
        const gmr_result_t result=gmr_register(r,&d,&h);
        if(result!=GMR_OK)return result;
    }
    return GMR_OK;
}
static gmr_sample_t sample(energy_display_reading_t d,uint64_t now)
{
    gmr_sample_t s={0};s.type=GMR_F64;s.received_ms=now;
    switch(d.state){
    case ENERGY_DISPLAY_VALID:s.quality=GMR_VALID;s.value.f64=d.watts;break;
    case ENERGY_DISPLAY_STALE:s.quality=GMR_STALE;break;
    case ENERGY_DISPLAY_INVALID:s.quality=GMR_INVALID;break;
    default:s.quality=GMR_MISSING;break;
    }
    return s;
}
gmr_result_t energy_gmr_bench_case(gmr_t *r,unsigned scenario,uint64_t now,energy_display_data_t *out)
{
    if(!r||!out)return GMR_BAD_ARGUMENT;
    energy_display_data_t fixture;
    energy_bench_scenario(scenario,&fixture);
    gmr_update_t u[3]={{1,sample(fixture.pv,now)},{2,sample(fixture.grid,now)},{3,sample(fixture.house,now)}};
    const gmr_result_t result=gmr_write_batch(r,GMR_SIMULATOR,u,3);
    if(result!=GMR_OK)return result;
    energy_gmr_read(r,now,out);
    out->simulated=true;
    out->consumers=fixture.consumers;out->consumer_count=fixture.consumer_count;
    out->history=fixture.history;out->history_count=fixture.history_count;
    out->consumer_boundaries_verified=fixture.consumer_boundaries_verified;
    /* Battery and day counters have no GMR contract yet: demonstration only. */
    out->battery_installed=fixture.battery_installed;
    out->battery=fixture.battery;out->battery_soc=fixture.battery_soc;
    out->pv_today=fixture.pv_today;out->house_today=fixture.house_today;
    out->tariff_high=fixture.tariff_high;out->tariff_low=fixture.tariff_low;
    /* Per-phase readings are not registered on the bench: demonstration only. */
    for(size_t i=0;i<3;i++){
        out->phase_current[i]=fixture.phase_current[i];
        out->phase_power[i]=fixture.phase_power[i];
    }
    return GMR_OK;
}

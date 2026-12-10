#include "energy_gmr.h"
#include "gmr_registry.h"
#include "energy_presenter.h"
#include <string.h>

/* Production mapping order; currents are in A, powers in W, day counters and tariff
 * registers in kWh, state of charge in %. */
typedef struct { const char *name,*unit; bool signed_value; } entity_t;
static const entity_t entities[]={
    {"energy.pv_power","W",false},{"energy.grid_power","W",true},{"energy.house_power","W",false},
    {"energy.l1_current","A",false},{"energy.l2_current","A",false},{"energy.l3_current","A",false},
    {"energy.l1_power","W",true},{"energy.l2_power","W",true},{"energy.l3_power","W",true},
    {"energy.pv_today_energy","kWh",false},{"energy.house_today_energy","kWh",false},
    {"energy.tariff_high_energy","kWh",false},{"energy.tariff_low_energy","kWh",false},
    {"energy.battery_power","W",true},{"energy.battery_soc","%",false},
};
enum { ENTITY_COUNT=sizeof entities/sizeof entities[0], BATTERY_POWER=13, FIRST_QUANTITY=9 };
/* Quantities (kWh, %) reuse the reading evaluation; the value travels in .watts. */
static energy_display_quantity_t quantity(energy_display_reading_t r)
{
    return (energy_display_quantity_t){r.state,r.watts};
}

static energy_display_reading_t reading(const gmr_sample_t *s,uint64_t now,bool signed_value)
{
    switch(s->quality){
    case GMR_MISSING:return energy_present_reading(energy_unavailable(ENERGY_MISSING));
    case GMR_STALE:return energy_present_reading(energy_unavailable(ENERGY_STALE));
    case GMR_INVALID:return energy_present_reading(energy_unavailable(ENERGY_INVALID));
    case GMR_VALID:break;
    default:return energy_present_reading(energy_unavailable(ENERGY_INVALID));
    }
    if(s->type!=GMR_F64)return energy_present_reading(energy_unavailable(ENERGY_INVALID));
    const uint64_t age=now>=s->received_ms?now-s->received_ms:0;
    /* Relative time only: reuse the existing plausibility/freshness evaluator,
     * without interpreting a boot-relative timestamp as a UTC date. */
    const energy_measurement_t m={ENERGY_GOOD,s->value.f64,-(double)age/1000.0,true};
    return energy_present_reading(energy_read(m,energy_presenter_config(0),signed_value));
}
void energy_gmr_read(gmr_t *r,uint64_t now,energy_display_data_t *out)
{
    if(!out)return;
    const energy_display_reading_t missing={ENERGY_DISPLAY_MISSING,NAN};
    const energy_display_quantity_t none={ENERGY_DISPLAY_MISSING,NAN};
    const energy_display_data_t empty={.pv=missing,.grid=missing,.house=missing,
        .phase_current={missing,missing,missing},.phase_power={missing,missing,missing},
        .battery=missing,.battery_soc=none,.pv_today=none,.house_today=none,.tariff_high=none,.tariff_low=none};
    *out=empty;
    if(!r)return;
    gmr_versions_t v;
    if(gmr_versions(r,&v)!=GMR_OK)return;
    energy_display_data_t result=empty;
    energy_display_reading_t quantities[ENTITY_COUNT-FIRST_QUANTITY];
    for(size_t i=0;i<ENTITY_COUNT-FIRST_QUANTITY;i++)quantities[i]=missing;
    energy_display_reading_t *dest[ENTITY_COUNT]={&result.pv,&result.grid,&result.house,
        &result.phase_current[0],&result.phase_current[1],&result.phase_current[2],
        &result.phase_power[0],&result.phase_power[1],&result.phase_power[2],
        &quantities[0],&quantities[1],&quantities[2],&quantities[3],&result.battery,&quantities[5]};
    gmr_handle_t handles[ENTITY_COUNT];
    size_t index[ENTITY_COUNT],count=0;
    for(size_t i=0;i<ENTITY_COUNT;i++){
        gmr_handle_t h=0;
        const gmr_result_t found=gmr_find(r,GMR_LOCAL,entities[i].name,&h);
        if(found==GMR_NOT_FOUND)continue;
        /* A battery source exists; the Energy setting still decides whether it is shown. */
        if(i==BATTERY_POWER)result.battery_installed=true;
        if(found!=GMR_OK){dest[i]->state=ENERGY_DISPLAY_INVALID;continue;}
        gmr_descriptor_t d;
        if(gmr_describe(r,GMR_LOCAL,h,&d)!=GMR_OK)return;
        if(strcmp(d.name,entities[i].name)||d.type!=GMR_F64||strcmp(d.unit,entities[i].unit)){
            dest[i]->state=ENERGY_DISPLAY_INVALID;continue;
        }
        handles[count]=h;index[count++]=i;
    }
    gmr_sample_t samples[ENTITY_COUNT];
    if(count){
        if(gmr_read_batch_fenced(r,GMR_LOCAL,handles,count,now,v.revision,samples,NULL)!=GMR_OK)return;
        for(size_t i=0;i<count;i++)*dest[index[i]]=reading(&samples[i],now,entities[index[i]].signed_value);
    }else{
        gmr_versions_t after;
        if(gmr_versions(r,&after)!=GMR_OK||after.revision!=v.revision)return;
    }
    result.pv_today=quantity(quantities[0]);
    result.house_today=quantity(quantities[1]);
    result.tariff_high=quantity(quantities[2]);
    result.tariff_low=quantity(quantities[3]);
    result.battery_soc=quantity(quantities[5]);
    *out=result;
}

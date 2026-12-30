#include "energy_gmr.h"
#include "gmr_registry.h"
#include "energy_presenter.h"
#include <stdio.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#else
#define EXT_RAM_BSS_ATTR
#endif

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
/* The consumer list of the energy update message (#104): slot k holds
 * "energy.consumer_<k>_name" (TEXT) and "energy.consumer_<k>_power" (W), in list order.
 * The returned list borrows this storage until the next read (one reader: the GUI). */
enum { CONSUMER_SLOTS=8, CONSUMER_FIELDS=2*CONSUMER_SLOTS };
static char consumer_names[CONSUMER_SLOTS][GMR_TEXT_CAP];
static energy_display_consumer_t consumer_list[CONSUMER_SLOTS];

static bool resolve_consumers(gmr_t *r,gmr_handle_t *handles,energy_display_data_t *out)
{
    size_t present=0;
    bool invalid=false;
    for(size_t i=0;i<CONSUMER_FIELDS;i++){
        char name[GMR_NAME_CAP];
        const bool power=i%2!=0;
        snprintf(name,sizeof name,"energy.consumer_%u_%s",(unsigned)(i/2+1),power?"power":"name");
        const gmr_result_t found=gmr_find(r,GMR_LOCAL,name,&handles[i]);
        if(found==GMR_NOT_FOUND)continue;
        present++;
        gmr_descriptor_t d;
        if(found!=GMR_OK||gmr_describe(r,GMR_LOCAL,handles[i],&d)!=GMR_OK||strcmp(d.name,name)||
           (power?(d.type!=GMR_F64||strcmp(d.unit,"W")):d.type!=GMR_TEXT))invalid=true;
    }
    if(!present)return false;                               /* no consumer source */
    if(invalid||present!=CONSUMER_FIELDS){out->consumers_state=ENERGY_DISPLAY_INVALID;return false;}
    return true;
}

static void present_consumers(const gmr_sample_t *s,uint64_t now,energy_display_data_t *out)
{
    bool invalid=false,stale=false;
    const double ceiling_ms=energy_presenter_config(0).stale_after_s*1000.0;
    size_t n=0;
    for(size_t k=0;k<CONSUMER_SLOTS;k++){
        const gmr_sample_t *name=&s[2*k];
        if(name->quality==GMR_MISSING)continue;            /* past the end of the latest list */
        if(name->quality==GMR_STALE){stale=true;continue;}
        if(name->quality!=GMR_VALID||name->type!=GMR_TEXT||!name->value.text[0]){invalid=true;continue;}
        const uint64_t age=now>=name->received_ms?now-name->received_ms:0;
        if((double)age>ceiling_ms){stale=true;continue;}
        memcpy(consumer_names[n],name->value.text,sizeof consumer_names[n]);
        consumer_names[n][GMR_TEXT_CAP-1]=0;
        consumer_list[n]=(energy_display_consumer_t){consumer_names[n],reading(&s[2*k+1],now,false)};
        n++;
    }
    if(invalid||stale){
        out->consumers_state=invalid?ENERGY_DISPLAY_INVALID:ENERGY_DISPLAY_STALE;   /* never a partial list */
        return;
    }
    if(!n)return;
    out->consumers=consumer_list;
    out->consumer_count=n;
    out->consumers_state=ENERGY_DISPLAY_VALID;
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
    gmr_handle_t handles[ENTITY_COUNT+CONSUMER_FIELDS];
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
    /* A revision fence protects descriptors, not value generations. Copy all
     * values under one registry lock, then present the private copy. Even an
     * empty batch checks the revision. Keep scratch off the GUI stack. */
    const bool consumers=resolve_consumers(r,handles+count,&result);
    const size_t total=count+(consumers?CONSUMER_FIELDS:0);
    static EXT_RAM_BSS_ATTR gmr_sample_t samples[ENTITY_COUNT+CONSUMER_FIELDS];
    if(gmr_read_batch_fenced(r,GMR_LOCAL,handles,total,now,v.revision,samples,NULL)!=GMR_OK)return;
    if(count){
        bool invalid=false,stale=false;
        for(size_t i=0;i<count;i++){
            energy_display_reading_t *field=dest[index[i]];
            *field=reading(&samples[i],now,entities[index[i]].signed_value);
            if(field->state==ENERGY_DISPLAY_VALID){
                result.has_sample=true;
                if(samples[i].received_ms>result.received_ms)result.received_ms=samples[i].received_ms;
            }
            if(field->state==ENERGY_DISPLAY_INVALID)invalid=true;
            if(field->state==ENERGY_DISPLAY_STALE)stale=true;
        }
        result.expired=stale && !invalid && !result.has_sample;
    }
    if(consumers)present_consumers(samples+count,now,&result);
    result.pv_today=quantity(quantities[0]);
    result.house_today=quantity(quantities[1]);
    result.tariff_high=quantity(quantities[2]);
    result.tariff_low=quantity(quantities[3]);
    result.battery_soc=quantity(quantities[5]);
    *out=result;
}

#include "energy_gmr.h"
#include "gmr_registry.h"
#include "energy_presenter.h"
#include <string.h>

static const char *const names[]={"energy.pv_power","energy.grid_power","energy.house_power"};

static energy_display_reading_t reading(const gmr_sample_t *s,uint64_t now,bool signed_power)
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
    return energy_present_reading(energy_read(m,energy_presenter_config(0),signed_power));
}
void energy_gmr_read(gmr_t *r,uint64_t now,energy_display_data_t *out)
{
    if(!out)return;
    const energy_display_reading_t missing={ENERGY_DISPLAY_MISSING,NAN};
    const energy_display_data_t empty={.pv=missing,.grid=missing,.house=missing};
    *out=empty;
    if(!r)return;
    gmr_versions_t v;
    if(gmr_versions(r,&v)!=GMR_OK)return;
    energy_display_data_t result=empty;
    energy_display_reading_t *dest[]={&result.pv,&result.grid,&result.house};
    gmr_handle_t handles[3];
    size_t index[3],count=0;
    for(size_t i=0;i<3;i++){
        gmr_handle_t h=0;
        const gmr_result_t found=gmr_find(r,GMR_LOCAL,names[i],&h);
        if(found==GMR_NOT_FOUND)continue;
        if(found!=GMR_OK){dest[i]->state=ENERGY_DISPLAY_INVALID;continue;}
        gmr_descriptor_t d;
        if(gmr_describe(r,GMR_LOCAL,h,&d)!=GMR_OK)return;
        if(strcmp(d.name,names[i])||d.type!=GMR_F64||strcmp(d.unit,"W")){
            dest[i]->state=ENERGY_DISPLAY_INVALID;continue;
        }
        handles[count]=h;index[count++]=i;
    }
    gmr_sample_t samples[3];
    if(count){
        if(gmr_read_batch_fenced(r,GMR_LOCAL,handles,count,now,v.revision,samples,NULL)!=GMR_OK)return;
        for(size_t i=0;i<count;i++)*dest[index[i]]=reading(&samples[i],now,index[i]==1);
    }else{
        gmr_versions_t after;
        if(gmr_versions(r,&after)!=GMR_OK||after.revision!=v.revision)return;
    }
    *out=result;
}

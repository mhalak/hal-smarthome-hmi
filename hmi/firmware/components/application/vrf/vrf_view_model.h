#pragma once
#include "hvac_view_model.h"

typedef enum { VRF_UNKNOWN=0,VRF_OFF,VRF_IDLE,VRF_HEATING,VRF_COOLING,VRF_FAN,VRF_FAULT } vrf_state_t;
typedef enum { VRF_EFF_UNKNOWN=0,VRF_EFF_HEATING_COP,VRF_EFF_COOLING_EER_WW } vrf_efficiency_kind_t;
typedef struct {
    const char *id,*name,*diagnostic;
    vrf_state_t state;
    hvac_quality_t quality;
    hvac_reading_t local_temperature,setpoint;
} vrf_unit_t;
typedef struct { size_t total,available,active,faults; } vrf_summary_t;
typedef struct {
    const vrf_unit_t *units;
    size_t unit_count;
    vrf_state_t system_state;
    hvac_quality_t system_quality;
    hvac_reading_t modulation,efficiency;
    hvac_mod_unit_t modulation_unit;
    vrf_efficiency_kind_t efficiency_kind;
    bool simulated;
} vrf_display_data_t;

static inline vrf_state_t vrf_effective_state(const vrf_unit_t *u)
{
    if(!u||u->quality!=HVAC_VALID||u->state<=VRF_UNKNOWN||u->state>VRF_FAULT)
        return VRF_UNKNOWN;
    return u->state;
}
static inline vrf_summary_t vrf_summary(const vrf_unit_t *units,size_t n)
{
    vrf_summary_t s={0};
    if(!units)return s;
    s.total=n;
    for(size_t i=0;i<n;i++){
        vrf_state_t state=vrf_effective_state(&units[i]);
        if(state==VRF_UNKNOWN)continue;
        s.available++;
        if(state==VRF_HEATING||state==VRF_COOLING||state==VRF_FAN)s.active++;
        if(state==VRF_FAULT)s.faults++;
    }
    return s;
}
/* Only a unique nonempty stable ID may identify a unit across refreshes. */
static inline bool vrf_find_unit(const vrf_unit_t *units,size_t n,const char *id,size_t *out)
{
    if(!units||!id||!*id||!out)return false;
    size_t index=0;
    bool found=false;
    for(size_t i=0;i<n;i++){
        if(units[i].id&&strcmp(id,units[i].id)==0){
            if(found)return false;
            index=i;found=true;
        }
    }
    if(found)*out=index;
    return found;
}
static inline bool vrf_efficiency_valid(const vrf_display_data_t *d)
{
    if(!d||d->system_quality!=HVAC_VALID||d->efficiency.state!=HVAC_VALID||
       !isfinite(d->efficiency.value)||d->efficiency.value<=0)return false;
    return (d->system_state==VRF_HEATING&&d->efficiency_kind==VRF_EFF_HEATING_COP)||
           (d->system_state==VRF_COOLING&&d->efficiency_kind==VRF_EFF_COOLING_EER_WW);
}

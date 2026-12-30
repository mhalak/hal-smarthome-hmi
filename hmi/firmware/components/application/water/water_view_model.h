#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <math.h>

typedef enum { WATER_MISSING=0,WATER_VALID,WATER_STALE,WATER_INVALID } water_quality_t;
typedef struct { water_quality_t state;double value; } water_reading_t;
typedef enum { WATER_LEAK_UNKNOWN=0,WATER_DRY,WATER_WET } water_leak_state_t;
typedef struct { const char *name;water_leak_state_t state; } water_leak_t;
typedef enum { WATER_VALVE_UNKNOWN=0,WATER_VALVE_OPEN,WATER_VALVE_CLOSED,
    WATER_VALVE_COMMAND_OPEN,WATER_VALVE_COMMAND_CLOSED,WATER_RELAY_OFF } water_valve_t;
typedef enum { WATER_FILTER_UNKNOWN=0,WATER_FILTER_NORMAL,WATER_FILTER_WARNING,
    WATER_FILTER_CRITICAL,WATER_FILTER_OVERDUE } water_filter_state_t;
typedef struct {
    const char *cartridge,*last_service,*due_date;
    water_reading_t price_cents;
    bool volume_enabled,time_enabled,partial_volume;
    water_reading_t volume_percent,time_percent;
    water_reading_t volume_l,volume_limit_l,age_days,age_limit_days;
} water_filter_t;
typedef struct { const char *date,*description; } water_service_t;
typedef struct {
    water_reading_t flow_lpm,total_m3,month_m3,today_m3,year_m3;
    water_valve_t valve;
    const char *softener_status;
    water_filter_t filters[3];
    const water_leak_t *leaks;
    size_t leak_count;
    const water_service_t *services;
    size_t service_count;
    bool simulated;
} water_display_data_t;

static inline bool water_reading_valid(water_reading_t r)
{
    return r.state==WATER_VALID && isfinite(r.value) && r.value>=0;
}
typedef enum { WATER_IDLE, WATER_FLOWING, WATER_ISOLATED, WATER_CONFLICT } water_path_t;
static inline water_path_t water_path(water_valve_t valve,water_reading_t flow)
{
    const bool flowing=water_reading_valid(flow)&&flow.value>0;
    if(valve==WATER_VALVE_CLOSED||valve==WATER_RELAY_OFF)return flowing?WATER_CONFLICT:WATER_ISOLATED;
    return flowing?WATER_FLOWING:WATER_IDLE;
}
static inline water_reading_t water_remaining(water_reading_t used,water_reading_t limit)
{
    water_reading_t result={WATER_MISSING,0};
    if(water_reading_valid(used)&&water_reading_valid(limit)&&limit.value>0){
        result.state=WATER_VALID;
        if(used.value<limit.value)result.value=limit.value-used.value;
    }
    return result;
}
static inline water_leak_state_t water_leak_summary(const water_leak_t *leaks,size_t count)
{
    if(!leaks||!count)return WATER_LEAK_UNKNOWN;
    bool all_dry=true;
    for(size_t i=0;i<count;i++){
        if(leaks[i].state==WATER_WET)return WATER_WET;
        if(leaks[i].state!=WATER_DRY)all_dry=false;
    }
    return all_dry?WATER_DRY:WATER_LEAK_UNKNOWN;
}
static inline bool water_valve_feedback(water_valve_t v)
{
    return v==WATER_VALVE_OPEN||v==WATER_VALVE_CLOSED;
}
/* A later meter sample is only a lower bound. Never replace a supplied
 * cartridge reading (including zero), or turn a meter reset into usage. */
static inline void water_filter_apply_meter(water_filter_t *f,water_reading_t total_m3,double first_l)
{
    if(!f->volume_enabled || water_reading_valid(f->volume_l) ||
       !water_reading_valid(total_m3) || !isfinite(first_l) || first_l<0)return;
    const double measured=total_m3.value*1000.0-first_l;
    if(!isfinite(measured) || measured<0)return;
    f->volume_l=(water_reading_t){WATER_VALID,measured};
    f->partial_volume=true;
    if(!water_reading_valid(f->volume_percent) && water_reading_valid(f->volume_limit_l) &&
       f->volume_limit_l.value>0)
        f->volume_percent=(water_reading_t){WATER_VALID,measured/f->volume_limit_l.value*100.0};
}
static inline bool water_filter_incomplete(const water_filter_t *f)
{
    return !f || f->partial_volume || (!f->volume_enabled&&!f->time_enabled) ||
        (f->volume_enabled&&!water_reading_valid(f->volume_percent)) ||
        (f->time_enabled&&!water_reading_valid(f->time_percent));
}
/* Use the worst known criterion. Completeness is displayed independently. */
static inline double water_filter_percent(const water_filter_t *f)
{
    if(!f)return -1;
    double p=-1;
    if(f->volume_enabled&&water_reading_valid(f->volume_percent))p=f->volume_percent.value;
    if(f->time_enabled&&water_reading_valid(f->time_percent)&&f->time_percent.value>p)p=f->time_percent.value;
    return p;
}
static inline water_filter_state_t water_filter_criterion(bool enabled,water_reading_t used)
{
    if(!enabled || !water_reading_valid(used))return WATER_FILTER_UNKNOWN;
    const double p=used.value;
    if(p>=100)return WATER_FILTER_OVERDUE;
    if(p>=95)return WATER_FILTER_CRITICAL;
    if(p>=80)return WATER_FILTER_WARNING;
    return WATER_FILTER_NORMAL;
}
static inline water_filter_state_t water_filter_state(const water_filter_t *f)
{
    const water_reading_t worst={WATER_VALID,water_filter_percent(f)};
    return water_filter_criterion(true,worst);
}

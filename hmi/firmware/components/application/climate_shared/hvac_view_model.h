#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <math.h>
#include <string.h>

typedef enum { HVAC_MISSING=0,HVAC_VALID,HVAC_STALE,HVAC_INVALID,HVAC_UNSUPPORTED } hvac_quality_t;
typedef struct { hvac_quality_t state;double value; } hvac_reading_t;
typedef enum { HVAC_MOD_UNKNOWN=0,HVAC_MOD_PERCENT,HVAC_MOD_HZ } hvac_mod_unit_t;
typedef enum { HVAC_COP_UNKNOWN=0,HVAC_COP_SYSTEM,HVAC_COP_COMPRESSOR } hvac_cop_scope_t;
typedef enum { HVAC_MODE_UNKNOWN=0,HVAC_MODE_IDLE,HVAC_MODE_HEATING,HVAC_MODE_DHW,HVAC_MODE_DEFROST,HVAC_MODE_FAULT } hvac_mode_t;
typedef struct {
    const char *id,*name,*floor;
    hvac_reading_t temperature;
} indoor_zone_t;
typedef struct { size_t total,valid;double celsius; } indoor_average_t;
typedef struct { const char *name;hvac_reading_t temperature; } hvac_sensor_t;
typedef enum { HVAC_DEFROST_UNKNOWN=0,HVAC_DEFROST_NO,HVAC_DEFROST_YES } hvac_defrost_t;
enum { HVAC_HISTORY_HOURS=24 };
typedef struct { hvac_reading_t modulation;hvac_defrost_t defrost; } hvac_hour_t;
typedef struct {
    hvac_reading_t supply,return_temp,dhw,dhw_target,modulation,cop;
    hvac_mod_unit_t modulation_unit;
    hvac_cop_scope_t cop_scope;
    hvac_mode_t mode;
    const char *ventilation_status,*last_cleaning,*last_replacement;
    const hvac_sensor_t *extra_temperatures;
    size_t extra_count;
    const indoor_zone_t *zones;
    size_t zone_count;
    const hvac_hour_t *history;
    size_t history_count;
    bool defrost_count_known;
    unsigned defrost_starts;
    bool simulated;
} hvac_display_data_t;

static inline bool hvac_reading_valid(hvac_reading_t r,double min,double max)
{
    return r.state==HVAC_VALID&&isfinite(r.value)&&r.value>=min&&r.value<=max;
}
static inline bool hvac_modulation_valid(hvac_reading_t r,hvac_mod_unit_t u)
{
    return u==HVAC_MOD_PERCENT?hvac_reading_valid(r,0,100):
           u==HVAC_MOD_HZ?hvac_reading_valid(r,0,10000):false;
}
static inline bool hvac_cop_valid(hvac_reading_t r,hvac_cop_scope_t scope)
{
    return (scope==HVAC_COP_SYSTEM||scope==HVAC_COP_COMPRESSOR)&&
           r.state==HVAC_VALID&&isfinite(r.value)&&r.value>0;
}
static inline bool indoor_zone_unique(const indoor_zone_t *z,size_t i)
{
    if(!z||!z[i].id||!*z[i].id)return false;
    for(size_t j=0;j<i;j++)
        if(z[j].id&&strcmp(z[j].id,z[i].id)==0)return false;
    return true;
}
/* Equal weight, one representative reading per stable configured zone ID.
 * First duplicate wins, even if stale; the producer must resolve duplicates. */
static inline indoor_average_t indoor_average(const indoor_zone_t *z,size_t n)
{
    indoor_average_t a={0,0,NAN};
    double sum=0;
    for(size_t i=0;z&&i<n;i++){
        if(!indoor_zone_unique(z,i))continue;
        a.total++;
        if(hvac_reading_valid(z[i].temperature,-100,100)){
            a.valid++;sum+=z[i].temperature.value;
        }
    }
    if(a.valid)a.celsius=sum/a.valid;
    return a;
}
static inline bool hvac_defrost_count(const hvac_display_data_t *d,unsigned *out)
{
    if(!d||!out||!d->defrost_count_known)return false;
    *out=d->defrost_starts;return true;
}

#pragma once
/* Per-phase load for the PHASES card and the current chart. Pure: no LVGL,
 * transport or clock; host-tested in hmi/tests/unit/test_energy_phase.py.
 *
 * The card shows L1..L3 in kW or in A, chosen with the kW | A toggle. Each
 * row is measured against the phase fuse: in A against the fuse itself, in
 * kW against fuse x 230 V. When a phase has only the other quantity, the
 * value is estimated at 230 V and marked "~". */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <math.h>
#include "energy_view_model.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ENERGY_PHASE_VOLTS 230.0
/* Above this share of the limit a bar turns amber; above 1.0 red. */
#define ENERGY_PHASE_HIGH 0.8
enum { ENERGY_PHASES=3 };
/* Phase fuse range and default in A; matches the Settings bounds. */
enum { ENERGY_FUSE_MIN_A=6, ENERGY_FUSE_MAX_A=63, ENERGY_FUSE_DEFAULT_A=25 };

typedef enum { ENERGY_UNIT_KW=0, ENERGY_UNIT_A } energy_unit_mode_t;
typedef enum { ENERGY_LOAD_NORMAL=0, ENERGY_LOAD_HIGH, ENERGY_LOAD_OVER } energy_load_level_t;

typedef struct {
    bool valid;
    bool estimated;           /* derived from the other quantity at 230 V */
    double value;             /* A in A mode, W in kW mode (signed power) */
    double fraction;          /* |value| / limit, 0 when not valid */
    energy_load_level_t level;
} energy_phase_load_t;

static inline unsigned energy_fuse_amps(unsigned fuse_a)
{
    return fuse_a<ENERGY_FUSE_MIN_A||fuse_a>ENERGY_FUSE_MAX_A?ENERGY_FUSE_DEFAULT_A:fuse_a;
}

/* Limit per phase in the unit of the mode: A, or W. */
static inline double energy_phase_limit(energy_unit_mode_t mode,unsigned fuse_a)
{
    const double amps=(double)energy_fuse_amps(fuse_a);
    return mode==ENERGY_UNIT_A?amps:amps*ENERGY_PHASE_VOLTS;
}

static inline energy_load_level_t energy_load_level(double fraction)
{
    return fraction>1.0?ENERGY_LOAD_OVER:fraction>ENERGY_PHASE_HIGH?ENERGY_LOAD_HIGH:ENERGY_LOAD_NORMAL;
}

static inline energy_phase_load_t energy_phase_load(const energy_display_data_t *d,size_t phase,
                                                    energy_unit_mode_t mode,unsigned fuse_a)
{
    energy_phase_load_t out={false,false,0.0,0.0,ENERGY_LOAD_NORMAL};
    if(!d||phase>=ENERGY_PHASES)return out;
    const energy_display_reading_t amps=d->phase_current[phase],watts=d->phase_power[phase];
    /* A current is a magnitude; a negative one is not a meter reading. */
    const bool amps_ok=energy_display_valid(amps)&&amps.watts>=0.0;
    const bool watts_ok=energy_display_valid(watts);
    if(mode==ENERGY_UNIT_A){
        if(amps_ok)out.value=amps.watts;
        else if(watts_ok){out.value=fabs(watts.watts)/ENERGY_PHASE_VOLTS;out.estimated=true;}
        else return out;
    }else{
        if(watts_ok)out.value=watts.watts;
        else if(amps_ok){out.value=amps.watts*ENERGY_PHASE_VOLTS;out.estimated=true;}
        else return out;
    }
    out.valid=true;
    out.fraction=fabs(out.value)/energy_phase_limit(mode,fuse_a);
    out.level=energy_load_level(out.fraction);
    return out;
}

/* True when at least one phase has a reading in either quantity. */
static inline bool energy_phases_available(const energy_display_data_t *d)
{
    for(size_t i=0;d&&i<ENERGY_PHASES;i++)
        if(energy_phase_load(d,i,ENERGY_UNIT_A,ENERGY_FUSE_DEFAULT_A).valid)return true;
    return false;
}

/* "12.4 A", "2.85 kW", "~2.85 kW" when estimated, "-- A" when missing. */
static inline void energy_format_phase_value(char *out,size_t len,energy_phase_load_t p,
                                             energy_unit_mode_t mode)
{
    const char *unit=mode==ENERGY_UNIT_A?"A":"kW";
    if(!p.valid){(void)snprintf(out,len,"-- %s",unit);return;}
    const char *mark=p.estimated?"~":"";
    if(mode==ENERGY_UNIT_A)(void)snprintf(out,len,"%s%.1f A",mark,p.value==0.0?0.0:p.value);
    else (void)snprintf(out,len,"%s%.2f kW",mark,p.value==0.0?0.0:p.value/1000.0);
}

/* The limit in the mode's unit: "25 A", "5.75 kW". */
static inline void energy_format_phase_limit(char *out,size_t len,energy_unit_mode_t mode,unsigned fuse_a)
{
    if(mode==ENERGY_UNIT_A)(void)snprintf(out,len,"%u A",energy_fuse_amps(fuse_a));
    else (void)snprintf(out,len,"%.2f kW",energy_phase_limit(mode,fuse_a)/1000.0);
}

/* "50 % of 25 A", "-- % of 5.75 kW" when missing. */
static inline void energy_format_phase_share(char *out,size_t len,energy_phase_load_t p,
                                             energy_unit_mode_t mode,unsigned fuse_a)
{
    char limit[16];
    energy_format_phase_limit(limit,sizeof limit,mode,fuse_a);
    if(!p.valid)(void)snprintf(out,len,"-- %% of %s",limit);
    else (void)snprintf(out,len,"%ld %% of %s",(long)lround(p.fraction*100.0),limit);
}

/* Spread between the most and the least loaded phase; needs all three. */
static inline bool energy_phase_imbalance(const energy_display_data_t *d,energy_unit_mode_t mode,
                                          double *out)
{
    double lo=INFINITY,hi=-INFINITY;
    for(size_t i=0;i<ENERGY_PHASES;i++){
        const energy_phase_load_t p=energy_phase_load(d,i,mode,ENERGY_FUSE_DEFAULT_A);
        if(!p.valid)return false;
        const double v=fabs(p.value);
        if(v<lo)lo=v;
        if(v>hi)hi=v;
    }
    if(out)*out=hi-lo;
    return true;
}

/* "Imbalance 15.8 A", "Imbalance 3.63 kW", "Imbalance --". */
static inline void energy_format_imbalance(char *out,size_t len,const energy_display_data_t *d,
                                           energy_unit_mode_t mode)
{
    double v;
    if(!energy_phase_imbalance(d,mode,&v))(void)snprintf(out,len,"Imbalance --");
    else if(mode==ENERGY_UNIT_A)(void)snprintf(out,len,"Imbalance %.1f A",v);
    else (void)snprintf(out,len,"Imbalance %.2f kW",v/1000.0);
}

/* "Fuse 3 x 25 A", "Limit 3 x 5.75 kW". */
static inline void energy_format_fuse(char *out,size_t len,energy_unit_mode_t mode,unsigned fuse_a)
{
    char limit[16];
    energy_format_phase_limit(limit,sizeof limit,mode,fuse_a);
    (void)snprintf(out,len,"%s 3 x %s",mode==ENERGY_UNIT_A?"Fuse":"Limit",limit);
}

/* Current chart: zero at the bottom, three equal steps up. The step is the
 * smallest round value in A that keeps the fuse and every point on the chart. */
static inline int32_t energy_current_step(const energy_display_hour_t *history,size_t count,
                                          unsigned fuse_a)
{
    double need=(double)energy_fuse_amps(fuse_a);
    for(size_t i=0;history&&i<count&&i<ENERGY_CHART_POINTS;i++)
        for(size_t j=0;j<ENERGY_PHASES;j++){
            const energy_display_reading_t r=history[i].phase[j];
            if(energy_display_valid(r)&&r.watts>need)need=r.watts;
        }
    static const int32_t steps[]={1,2,3,4,5,6,8,10,12,15,20,25,30,40,50,60,80,100,150,200,250,300,400,500};
    for(size_t i=0;i<sizeof steps/sizeof steps[0];i++)
        if(3.0*steps[i]>=need)return steps[i];
    return 500;
}

static inline int32_t energy_current_y(double amps,int32_t step,int32_t top,int32_t height)
{
    if(step<=0)step=10;
    if(amps<0.0)amps=0.0;
    if(amps>3.0*step)amps=3.0*step;
    return top+(int32_t)lround((3.0*step-amps)*height/(3.0*step));
}

#ifdef __cplusplus
}
#endif

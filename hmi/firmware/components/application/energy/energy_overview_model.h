#pragma once
/* Pure presentation rules for the Energy Overview V3 design
 * (hmi/docs/design/energy_overview_v3.md). No LVGL, transport or clock:
 * host-tested in hmi/tests/unit/test_energy_overview_model.py.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <math.h>
#include "energy_view_model.h"
#include "energy_consumer_breakdown.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Below this magnitude a power reads 0.0 kW and draws no flow arrow. */
#define ENERGY_FLOW_MIN_W 50.0

typedef enum {
    ENERGY_FLOW_IDLE=0,     /* no arrow, muted line */
    ENERGY_FLOW_TO_BUS,     /* source feeds the junction */
    ENERGY_FLOW_FROM_BUS    /* junction feeds the node */
} energy_flow_t;

typedef struct {
    energy_flow_t pv,grid,battery,house;
} energy_flows_t;

typedef struct { int32_t x,y; } energy_flow_point_t;

/* Walk a bounded orthogonal artwork path in logical pixels. Paths are
 * ordered node -> junction; reverse when power flows out of the junction.
 * Idle paths never have a pulse. Constant speed avoids implying a magnitude. */
static inline bool energy_flow_pulse_point(const energy_flow_point_t *path,size_t count,
                                          energy_flow_t flow,uint32_t phase,
                                          energy_flow_point_t *out)
{
    if(!path||count<2||!out||
       (flow!=ENERGY_FLOW_TO_BUS&&flow!=ENERGY_FLOW_FROM_BUS))return false;
    uint32_t total=0;
    for(size_t i=1;i<count;i++){
        const int32_t dx=path[i].x-path[i-1].x,dy=path[i].y-path[i-1].y;
        if(dx&&dy)return false;
        total+=(uint32_t)((dx<0?-dx:dx)+(dy<0?-dy:dy));
    }
    if(!total)return false;
    uint32_t distance=phase%total;
    if(flow==ENERGY_FLOW_FROM_BUS)distance=total-distance;
    for(size_t i=1;i<count;i++){
        const int32_t dx=path[i].x-path[i-1].x,dy=path[i].y-path[i-1].y;
        const uint32_t len=(uint32_t)((dx<0?-dx:dx)+(dy<0?-dy:dy));
        if(!len)continue;
        if(distance<=len){
            out->x=path[i-1].x+(dx>0?(int32_t)distance:dx<0?-(int32_t)distance:0);
            out->y=path[i-1].y+(dy>0?(int32_t)distance:dy<0?-(int32_t)distance:0);
            return true;
        }
        distance-=len;
    }
    return false;
}

/* Length of an orthogonal path in pixels; 0 for a missing, short or diagonal path. */
static inline uint32_t energy_flow_path_length(const energy_flow_point_t *path,size_t count)
{
    if(!path||count<2)return 0;
    uint32_t total=0;
    for(size_t i=1;i<count;i++){
        const int32_t dx=path[i].x-path[i-1].x,dy=path[i].y-path[i-1].y;
        if(dx&&dy)return 0;
        total+=(uint32_t)((dx<0?-dx:dx)+(dy<0?-dy:dy));
    }
    return total;
}

/* Pulses move at a constant speed; their density shows the power. At the
 * grid connection limit they are ENERGY_PULSE_MIN_SPACING px apart, at half
 * the power twice as far, so merged flows add up visibly. A small flow is
 * capped at ENERGY_PULSE_MAX_SPACING to stay visible. 0 means no pulses. */
enum { ENERGY_PULSE_MIN_SPACING=10, ENERGY_PULSE_MAX_SPACING=200 };
static inline uint32_t energy_pulse_spacing(double watts,double limit_w)
{
    if(!isfinite(watts)||!isfinite(limit_w)||limit_w<=0.0||watts==0.0)return 0;
    const double spacing=ENERGY_PULSE_MIN_SPACING*limit_w/fabs(watts);
    if(spacing>=ENERGY_PULSE_MAX_SPACING)return ENERGY_PULSE_MAX_SPACING;
    if(spacing<=ENERGY_PULSE_MIN_SPACING)return ENERGY_PULSE_MIN_SPACING;
    return (uint32_t)(spacing+0.5);
}

static inline bool energy_power_active(energy_display_reading_t r)
{
    return energy_display_valid(r) && fabs(r.watts)>=ENERGY_FLOW_MIN_W;
}

/* An unbound signal cannot report live power, even if a previous sample exists. */
static inline energy_display_reading_t energy_bound_power(energy_display_reading_t reading,bool bound)
{
    if(bound)return reading;
    return (energy_display_reading_t){ENERGY_DISPLAY_MISSING,NAN};
}

/* Battery participation comes from the Energy settings (HMI-ENG-013), not
 * from the data. Disabled: muted, its data ignored. Enabled without battery
 * telemetry: shown as missing, never as zero (HMI-ENG-015). */
static inline energy_display_data_t energy_apply_battery_setting(const energy_display_data_t *d,
                                                                 bool enabled)
{
    energy_display_data_t out=*d;
    if(!enabled || !d->battery_installed){
        out.battery=(energy_display_reading_t){ENERGY_DISPLAY_MISSING,NAN};
        out.battery_soc=(energy_display_quantity_t){ENERGY_DISPLAY_MISSING,NAN};
    }
    out.battery_installed=enabled;
    return out;
}

/* Solar participation comes from the Energy settings. Disabled: no PV
 * reading, day counter or history, so neither the flow nor the chart scale
 * uses it. The borrowed history is copied into `history` without PV. */
static inline energy_display_data_t energy_apply_solar_setting(const energy_display_data_t *d,
        bool shown,energy_display_hour_t history[ENERGY_CHART_POINTS])
{
    energy_display_data_t out=*d;
    if(shown)return out;
    out.pv=(energy_display_reading_t){ENERGY_DISPLAY_MISSING,NAN};
    out.pv_today=(energy_display_quantity_t){ENERGY_DISPLAY_MISSING,NAN};
    if(d->history){
        const size_t n=d->history_count<ENERGY_CHART_POINTS?d->history_count:ENERGY_CHART_POINTS;
        for(size_t i=0;i<n;i++){
            history[i]=d->history[i];
            history[i].pv=(energy_display_reading_t){ENERGY_DISPLAY_MISSING,NAN};
        }
        out.history=history;
        out.history_count=n;
    }
    return out;
}

/* A valid zero is still information; missing/invalid/stale is not. */
static inline bool energy_any_power_available(const energy_display_data_t *d)
{
    return d && (energy_display_valid(d->pv) || energy_display_valid(d->grid) ||
                 energy_display_valid(d->house) ||
                 (d->battery_installed && energy_display_valid(d->battery)));
}

/* Signed node power: grid +import/-export, battery +discharge/-charge. */
static inline energy_flow_t energy_signed_flow(energy_display_reading_t r)
{
    if(!energy_power_active(r))return ENERGY_FLOW_IDLE;
    return r.watts>0 ? ENERGY_FLOW_TO_BUS : ENERGY_FLOW_FROM_BUS;
}

static inline energy_flows_t energy_flows(const energy_display_data_t *d)
{
    energy_flows_t f={ENERGY_FLOW_IDLE,ENERGY_FLOW_IDLE,ENERGY_FLOW_IDLE,ENERGY_FLOW_IDLE};
    if(!d)return f;
    if(energy_power_active(d->pv) && d->pv.watts>0)f.pv=ENERGY_FLOW_TO_BUS;
    f.grid=energy_signed_flow(d->grid);
    if(d->battery_installed)f.battery=energy_signed_flow(d->battery);
    if(energy_power_active(d->house) && d->house.watts>0)f.house=ENERGY_FLOW_FROM_BUS;
    return f;
}

/* One decimal, as in the design ("5.0 kW", "-1.0 kW", "+0.7 kW"). */
static inline void energy_format_node_power(char *out,size_t len,
                                            energy_display_reading_t r,bool plus)
{
    if(!energy_display_valid(r))(void)snprintf(out,len,"-- kW");
    else if(fabs(r.watts)<ENERGY_FLOW_MIN_W)(void)snprintf(out,len,"0.0 kW");
    else (void)snprintf(out,len,plus&&r.watts>0?"+%.1f kW":"%.1f kW",r.watts/1000.0);
}

static inline const char *energy_state_word(energy_display_state_t s)
{
    switch(s){
    case ENERGY_DISPLAY_STALE:return "OFFLINE";
    case ENERGY_DISPLAY_VALID:
    case ENERGY_DISPLAY_INVALID:return "INVALID";
    default:return "NO DATA";
    }
}

/* What a node shows about its source, beyond the value:
 * NOT_SET  no topic/binding configured;
 * NO_DATA  configured, but nothing ever received (absent or misnamed topic);
 * ONLINE   fresh valid data (a valid zero is online);
 * OFFLINE  data was received but expired, or the connection dropped;
 * INVALID  data arrives but cannot be used (unit, range, malformed). */
typedef enum {
    ENERGY_SOURCE_NOT_SET=0,ENERGY_SOURCE_NO_DATA,ENERGY_SOURCE_ONLINE,
    ENERGY_SOURCE_OFFLINE,ENERGY_SOURCE_INVALID
} energy_source_status_t;

static inline energy_source_status_t energy_source_status(bool bound,energy_display_reading_t r)
{
    if(!bound)return ENERGY_SOURCE_NOT_SET;
    switch(r.state){
    case ENERGY_DISPLAY_VALID:
        return energy_display_valid(r)?ENERGY_SOURCE_ONLINE:ENERGY_SOURCE_INVALID;
    case ENERGY_DISPLAY_STALE:return ENERGY_SOURCE_OFFLINE;
    case ENERGY_DISPLAY_INVALID:return ENERGY_SOURCE_INVALID;
    default:return ENERGY_SOURCE_NO_DATA;
    }
}

static inline const char *energy_source_word(energy_source_status_t s)
{
    switch(s){
    case ENERGY_SOURCE_NOT_SET:return "NOT SET";
    case ENERGY_SOURCE_NO_DATA:return "NO DATA";
    case ENERGY_SOURCE_OFFLINE:return "OFFLINE";
    case ENERGY_SOURCE_INVALID:return "INVALID";
    default:return "";
    }
}

/* Node caption under the value, e.g. "GRID • EXPORT" or "SOLAR • OFFLINE". */
#define ENERGY_BULLET " \xE2\x80\xA2 "
static inline void energy_format_caption(char *out,size_t len,const char *name,
                                         energy_display_reading_t r,energy_flow_t flow,
                                         bool grid)
{
    if(!energy_display_valid(r))
        (void)snprintf(out,len,"%s" ENERGY_BULLET "%s",name,energy_state_word(r.state));
    else if(grid && flow!=ENERGY_FLOW_IDLE)
        (void)snprintf(out,len,"%s" ENERGY_BULLET "%s",name,
                       flow==ENERGY_FLOW_TO_BUS?"IMPORT":"EXPORT");
    else (void)snprintf(out,len,"%s",name);
}

static inline const char *energy_battery_state(const energy_display_data_t *d)
{
    if(!energy_display_valid(d->battery))return energy_state_word(d->battery.state);
    const energy_flow_t f=energy_signed_flow(d->battery);
    return f==ENERGY_FLOW_TO_BUS?"DISCHARGING":f==ENERGY_FLOW_FROM_BUS?"CHARGING":"IDLE";
}

/* State of charge 0..100, or -1 when unknown or out of range. */
static inline int energy_battery_soc(const energy_display_data_t *d)
{
    const energy_display_quantity_t q=d->battery_soc;
    if(!energy_quantity_valid(q) || q.value<0 || q.value>100)return -1;
    return (int)lround(q.value);
}

static inline void energy_format_kwh(char *out,size_t len,energy_display_quantity_t q)
{
    if(!energy_quantity_valid(q) || q.value<0)(void)snprintf(out,len,"--");
    else (void)snprintf(out,len,"%.1f",q.value);
}

/* Sized so the longest counter ("1000000000.0") always fits. */
typedef struct { char pv[64],house[64],tariff[64]; } energy_footer_text_t;
static inline void energy_format_footer(energy_footer_text_t *out,const energy_display_data_t *d)
{
    char a[24],b[24];
    energy_format_kwh(a,sizeof a,d->pv_today);
    (void)snprintf(out->pv,sizeof out->pv,"PV TODAY" ENERGY_BULLET "%s kWh",a);
    energy_format_kwh(a,sizeof a,d->house_today);
    (void)snprintf(out->house,sizeof out->house,"HOUSE TODAY" ENERGY_BULLET "%s kWh",a);
    energy_format_kwh(a,sizeof a,d->tariff_high);
    energy_format_kwh(b,sizeof b,d->tariff_low);
    (void)snprintf(out->tariff,sizeof out->tariff,"VT %s / NT %s kWh",a,b);
}

/* One reference for the visible window. Use House power or the mean of
 * measured phase currents. Missing slots contribute neither value nor weight. */
static inline energy_display_reading_t energy_chart_average(const energy_display_data_t *d,bool amps)
{
    double sum=0;
    unsigned count=0;
    if(d&&d->history){
        for(size_t i=0;i<d->history_count&&i<ENERGY_CHART_POINTS;i++){
            const energy_display_hour_t *h=&d->history[i];
            const energy_chart_weights_t *w=d->history_weights?&d->history_weights[i]:NULL;
            for(size_t k=0;k<(amps?3u:1u);k++){
                const energy_display_reading_t r=amps?h->phase[k]:h->house;
                if(!energy_display_valid(r)||(amps&&r.watts<0))continue;
                const unsigned n=w?(amps?w->phase[k]:w->house):1;
                sum+=r.watts*n;
                count+=n;
            }
        }
    }
    if(!count)return (energy_display_reading_t){ENERGY_DISPLAY_MISSING,NAN};
    return (energy_display_reading_t){ENERGY_DISPLAY_VALID,sum/count};
}

/* History chart: three equal intervals, top=2*step, zero, bottom=-step.
 * The step is the smallest 1/2/4/5 x 10^n W covering the visible data,
 * never below 1 kW. */
static inline int32_t energy_chart_step(const energy_display_data_t *d)
{
    double need=0;
    if(d && d->history){
        const size_t n=d->history_count<ENERGY_CHART_POINTS?d->history_count:ENERGY_CHART_POINTS;
        for(size_t i=0;i<n;i++){
            const energy_display_reading_t v[]={d->history[i].pv,d->history[i].house,d->history[i].grid};
            for(size_t j=0;j<3;j++){
                if(!energy_display_valid(v[j]))continue;
                const double w=v[j].watts>0?v[j].watts/2.0:-v[j].watts;
                if(w>need)need=w;
            }
        }
    }
    static const int32_t mantissa[]={1,2,4,5};
    for(int32_t scale=1000;scale<=1000000;scale*=10)
        for(size_t i=0;i<4;i++)
            if(mantissa[i]*scale>=need)return mantissa[i]*scale;
    return 2000000;
}

/* Pixel row for a value, clamped to the plotted range. */
static inline int32_t energy_chart_y(double watts,int32_t step,int32_t top,int32_t height)
{
    if(step<=0)step=1000;
    if(watts>2.0*step)watts=2.0*step;
    if(watts<-(double)step)watts=-(double)step;
    return top+(int32_t)lround((2.0*step-watts)*height/(3.0*step));
}

/* Chart time base: title, the five axis labels (left to right) and the next
 * base on a tap (1 h, 6 h, 24 h, then 1 h again). */
static inline const char *energy_span_title(energy_history_span_t span)
{
    return span==ENERGY_SPAN_1H?"Last hour":span==ENERGY_SPAN_6H?"Last 6 hours":"Last 24 hours";
}
static inline const char *energy_span_label(energy_history_span_t span,size_t index)
{
    static const char *const hour[]={"-60m","-45m","-30m","-15m","Now"};
    static const char *const six[]={"-6h","-4.5h","-3h","-1.5h","Now"};
    static const char *const day[]={"-24h","-18h","-12h","-6h","Now"};
    if(index>4)return "";
    return span==ENERGY_SPAN_1H?hour[index]:span==ENERGY_SPAN_6H?six[index]:day[index];
}
static inline energy_history_span_t energy_span_next(energy_history_span_t span)
{
    return span==ENERGY_SPAN_1H?ENERGY_SPAN_6H:span==ENERGY_SPAN_6H?ENERGY_SPAN_24H:ENERGY_SPAN_1H;
}

static inline int32_t energy_chart_x(size_t index,size_t count,int32_t left,int32_t width)
{
    if(count<2)return left;
    return left+(int32_t)lround((double)index*width/(double)(count-1));
}

/* Text of an empty consumer card: why the live list is empty. */
static inline const char *energy_consumers_empty_text(energy_display_state_t state)
{
    return state==ENERGY_DISPLAY_STALE?"Consumer data stale":
           state==ENERGY_DISPLAY_INVALID?"Consumer data invalid":"No consumer data";
}

/* The residual consumer is named exactly "Other". */
static inline bool energy_consumer_is_other(const char *name)
{
    return name && name[0]=='O' && name[1]=='t' && name[2]=='h' && name[3]=='e' &&
           name[4]=='r' && name[5]=='\0';
}

/* Consumer color by list position; the residual "Other" row stays grey. */
#define ENERGY_OTHER_COLOR 0x73808Du
static inline uint32_t energy_consumer_slot_color(size_t index,const char *name)
{
    static const uint32_t palette[]={0x49BDE9,0xC295ED,0xE8A15C,0x59AAA5,0xE07A8F};
    if(energy_consumer_is_other(name))return ENERGY_OTHER_COLOR;
    return palette[index%(sizeof palette/sizeof palette[0])];
}

/* Consumer list order: highest valid power first, then unavailable readings
 * in their original order, the residual "Other" last. Copies up to `max`
 * consumers into `out`; when they do not all fit, Other keeps the last place.
 * Considers at most ENERGY_CONSUMER_SORT_MAX inputs. Returns the count. */
enum { ENERGY_CONSUMER_SORT_MAX=32 };
static inline int energy_consumer_rank(const energy_display_consumer_t *c)
{
    return energy_consumer_is_other(c->name)?2:energy_display_valid(c->power)?0:1;
}
static inline size_t energy_consumers_by_power(const energy_display_data_t *d,
                                               energy_display_consumer_t *out,size_t max)
{
    if(!d || !d->consumers || !out || !max)return 0;
    const size_t n=d->consumer_count<ENERGY_CONSUMER_SORT_MAX?d->consumer_count:ENERGY_CONSUMER_SORT_MAX;
    size_t order[ENERGY_CONSUMER_SORT_MAX];
    for(size_t i=0;i<n;i++){
        /* Stable insertion: step past every entry that sorts after this one. */
        const energy_display_consumer_t *c=&d->consumers[i];
        const int rank=energy_consumer_rank(c);
        size_t at=i;
        while(at>0){
            const energy_display_consumer_t *p=&d->consumers[order[at-1]];
            const int prank=energy_consumer_rank(p);
            const bool after=prank>rank || (prank==0 && rank==0 && p->power.watts<c->power.watts);
            if(!after)break;
            order[at]=order[at-1];
            at--;
        }
        order[at]=i;
    }
    const size_t count=n<max?n:max;
    for(size_t i=0;i<count;i++)out[i]=d->consumers[order[i]];
    if(count<n && energy_consumer_is_other(d->consumers[order[n-1]].name))
        out[count-1]=d->consumers[order[n-1]];
    return count;
}

/* House ring segment for consumer i, in degrees clockwise from 12 o'clock.
 * Unavailable or zero shares have no segment; unallocated space stays neutral.
 * gap_deg is removed from the end of every segment. */
static inline bool energy_ring_segment(const energy_display_data_t *d,size_t i,
                                       double gap_deg,double *start,double *end)
{
    if(!energy_breakdown_available(d) || i>=d->consumer_count)return false;
    double before=0;
    for(size_t k=0;k<i;k++){
        const double s=energy_consumer_share(d,k);
        if(s>0)before+=s;
    }
    const double share=energy_consumer_share(d,i);
    if(share<=0)return false;
    const double sweep=share*360.0-gap_deg;
    if(sweep<1.0)return false;
    *start=before*360.0;
    *end=*start+sweep;
    return true;
}

#ifdef __cplusplus
}
#endif

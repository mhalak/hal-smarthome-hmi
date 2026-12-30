#pragma once
/* Screen-space interpolation only. Never feed projected data back into history.
 * A negative row is a gap, including missing, stale and invalid readings. */
#include "energy_events.h"

enum { ENERGY_MOTION_MS=400 };

static inline float energy_curve_ease(uint32_t ms)
{
    if(ms>=ENERGY_MOTION_MS)return 1;
    const float t=(float)ms/ENERGY_MOTION_MS;
    return t*t*(3-2*t);
}

/* Equal-duration buckets. A harmonic mean gives a horizontal tangent at a
 * reversal and bounds each cubic between its actual measurements. */
static inline float energy_curve_tangent(float a,float b)
{
    return a*b>0?2*a*b/(a+b):0;
}

static inline void energy_curve_project(float *row,const float *points,int count)
{
    const int intervals=count-1;
    int x0=0;
    row[0]=points[0];
    for(int i=1;i<count;i++){
        const int x1=(i*EVENT_WIDTH+intervals/2)/intervals;
        const float a=points[i-1],b=points[i];
        if(a<0 || b<0){
            for(int x=x0+1;x<x1;x++)row[x]=-1;
        }else{
            const float d=b-a;
            const float m0=i>1 && points[i-2]>=0?energy_curve_tangent(a-points[i-2],d):d;
            const float m1=i+1<count && points[i+1]>=0?energy_curve_tangent(d,points[i+1]-b):d;
            const float inv=1.f/(x1-x0);
            for(int x=x0+1;x<x1;x++){
                const float t=(x-x0)*inv;
                row[x]=a+t*(m0+t*(3*d-2*m0-m1+t*(m0+m1-2*d)));
            }
        }
        row[x1]=b;
        x0=x1;
    }
}

/* The 6 h and 24 h views regroup all buckets on each 75 s boundary. They
 * scroll by a fraction of a point. Clock resets and missed slots snap. */
static inline float energy_curve_scroll(uint32_t before,uint32_t now,uint32_t span)
{
    const unsigned slot=ENERGY_HISTORY_SLOT_MS/1000;
    if(!span || now<=before || now-before>2 || now/slot==before/slot)return 0;
    return (float)EVENT_WIDTH*slot*ENERGY_CHART_POINTS/((ENERGY_CHART_POINTS-1)*span);
}

static inline float energy_curve_at(const float *row,float x)
{
    if(x<=0)return row[0];
    if(x>=EVENT_WIDTH)return row[EVENT_WIDTH];
    const int i=(int)x;
    if(row[i]<0 || row[i+1]<0)return row[i+(x-i>=.5f)];
    return row[i]+(x-i)*(row[i+1]-row[i]);
}

/* Align both frames in time before blending so a peak moves left as one
 * peak. At Now reveal the incoming span. Never interpolate across a gap. */
static inline float energy_curve_mix(const float *from,const float *to,int x,float dx,float t)
{
    if(t==0)return from[x];
    if(t==1)return to[x];
    const float left=x-dx*(1-t),right=x+dx*t;
    const float a=energy_curve_at(from,right),b=energy_curve_at(to,left);
    const bool full_slot=dx>=EVENT_WIDTH/(ENERGY_CHART_POINTS-1);
    if(left<0 && full_slot)return a;
    if(a<0 || b<0 || (right>EVENT_WIDTH && full_slot))return b;
    return a+(b-a)*t;
}

/* Require a full second of regular timer callbacks before spending spare
 * time on digits. A missed frame immediately revokes the allowance. */
typedef struct { uint32_t last,steady_ms; bool sampled; } energy_frame_budget_t;

static inline void energy_frame_tick(energy_frame_budget_t *b,uint32_t now,uint32_t period)
{
    const uint32_t delta=now-b->last;
    if(!b->sampled || delta>period+period/2)b->steady_ms=0;
    else if(b->steady_ms<1000)b->steady_ms+=delta;
    b->last=now;
    b->sampled=true;
}

static inline bool energy_frame_ready(const energy_frame_budget_t *b)
{
    return b->steady_ms>=1000;
}

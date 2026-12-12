#pragma once
#include "energy_overview_model.h"
#include "energy_cull.h"

/* Design coordinates, inclusive. Keep headroom for labels and other widgets. */
enum { ENERGY_MAX_DAMAGE=8, PULSE_PAD=7 };
typedef struct { size_t count; energy_box_t box[ENERGY_MAX_DAMAGE]; } energy_damage_t;

static inline bool energy_damage_merge(energy_damage_t *d,energy_box_t b)
{
    for(size_t i=0;i<d->count;){
        const energy_box_t a=d->box[i];
        if(a.x2+1<b.x1||b.x2+1<a.x1||a.y2+1<b.y1||b.y2+1<a.y1){
            i++;
            continue;
        }
        if(a.x1<b.x1)b.x1=a.x1;
        if(a.y1<b.y1)b.y1=a.y1;
        if(a.x2>b.x2)b.x2=a.x2;
        if(a.y2>b.y2)b.y2=a.y2;
        d->box[i]=d->box[--d->count];
        i=0; /* The expanded box may touch one already visited. */
    }
    if(d->count==ENERGY_MAX_DAMAGE)return false;
    d->box[d->count++]=b;
    return true;
}

static inline bool energy_damage_add(energy_damage_t *d,const energy_flow_point_t *path,size_t count,
                                     energy_flow_t flow,uint32_t spacing,uint32_t phase)
{
    if(!spacing||!flow)return true;
    const uint32_t length=energy_flow_path_length(path,count);
    for(uint32_t pos=phase%spacing;pos<length;pos+=spacing){
        energy_flow_point_t p;
        if(!energy_flow_pulse_point(path,count,flow,pos,&p))return false;
        if(!energy_damage_merge(d,(energy_box_t){p.x-PULSE_PAD,p.y-PULSE_PAD,
                                                 p.x+PULSE_PAD,p.y+PULSE_PAD}))return false;
        if(spacing>=length-pos)break;
    }
    return true;
}

static inline bool energy_damage_worthwhile(const energy_damage_t *d,uint32_t track_area)
{
    uint32_t area=0;
    for(size_t i=0;i<d->count;i++){
        const energy_box_t b=d->box[i];
        area+=(uint32_t)(b.x2-b.x1+1)*(uint32_t)(b.y2-b.y1+1);
    }
    return area<track_area;
}

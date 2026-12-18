#pragma once
#include "energy_overview_model.h"

/* Artwork paths have a horizontal lead, then optionally a 14 px radius
 * quarter circle (22 px of travel) and a vertical leg to the bus. */
enum { ENERGY_BEND_RADIUS=14, ENERGY_ARC_LENGTH=22, ENERGY_UNIT_VECTOR=256 };
typedef struct { energy_flow_point_t p; int dx,dy; } energy_chevron_t;

static inline uint32_t energy_cable_length(const energy_flow_point_t *path,size_t count)
{
    const uint32_t length=energy_flow_path_length(path,count);
    if(count==2)return length;
    if(count!=3||!length||path[1].y!=path[0].y||path[1].x-path[0].x<ENERGY_BEND_RADIUS||
       path[2].x!=path[1].x)return 0;
    const int height=path[2].y-path[1].y;
    if(height>-ENERGY_BEND_RADIUS&&height<ENERGY_BEND_RADIUS)return 0;
    return length-2*ENERGY_BEND_RADIUS+ENERGY_ARC_LENGTH;
}

/* Phase zero is passage through the junction on every branch. A source
 * starts one cable length earlier than a sink of the same power. */
static inline uint32_t energy_cable_first(uint32_t length,energy_flow_t flow,
                                          uint32_t spacing,uint32_t phase)
{
    if(!spacing||!flow)return length;
    return (phase%spacing+(flow==ENERGY_FLOW_TO_BUS?length:0))%spacing;
}

static inline int energy_vector_pixel(int value)
{
    return (value+(value<0?-128:128))/ENERGY_UNIT_VECTOR;
}

/* Distance along a validated cable in the direction of flow. The tangent
 * uses Q8 to keep rotation and damage calculations off the floating point unit. */
static inline energy_chevron_t energy_cable_at(const energy_flow_point_t *path,size_t count,
                                                energy_flow_t flow,uint32_t distance)
{
    const int sign=flow==ENERGY_FLOW_TO_BUS?1:-1;
    const int d=sign>0?(int)distance:(int)energy_cable_length(path,count)-(int)distance;
    energy_chevron_t c={path[0],sign*ENERGY_UNIT_VECTOR,0};
    if(count==2){
        const int right=path[1].x>path[0].x?1:-1;
        c.p.x+=right*d;
        c.dx*=right;
        return c;
    }
    const int side=path[2].y>path[1].y?1:-1;
    const int entry=path[1].x-path[0].x-ENERGY_BEND_RADIUS;
    const int arc=d-entry;
    if(arc<0)c.p.x+=d;
    else if(arc<=ENERGY_ARC_LENGTH){
        /* round(256 * sin(i * pi / 44)), including both endpoints. */
        static const int16_t sine[]={0,18,36,54,72,89,106,123,138,153,168,181,193,205,215,225,233,240,246,250,253,255,256};
        const int s=sine[arc],cosine=sine[ENERGY_ARC_LENGTH-arc];
        c.p.x+=entry+energy_vector_pixel(ENERGY_BEND_RADIUS*s);
        c.p.y+=side*(ENERGY_BEND_RADIUS-energy_vector_pixel(ENERGY_BEND_RADIUS*cosine));
        c.dx=sign*cosine;
        c.dy=sign*side*s;
    }else{
        c.p.x=path[1].x;
        c.p.y+=side*(ENERGY_BEND_RADIUS+arc-ENERGY_ARC_LENGTH);
        c.dx=0;
        c.dy=sign*side*ENERGY_UNIT_VECTOR;
    }
    return c;
}

typedef struct { uint32_t pv,grid,battery,house; } energy_density_t;

/* Use a common scale even when local generation takes the combined load
 * above the grid limit. Never turn missing telemetry into an active link. */
static inline energy_density_t energy_density(const energy_display_data_t *d,double limit)
{
    const energy_flows_t f=energy_flows(d);
    const double pv=f.pv?d->pv.watts:0;
    const double grid=f.grid?d->grid.watts:0;
    const double battery=f.battery?d->battery.watts:0;
    double house=f.house?d->house.watts:0;
    const double net=pv+grid+battery;
    if(f.house&&f.pv&&f.grid&&(!d->battery_installed||energy_display_valid(d->battery))&&
       net>0&&isfinite(net))house=net;
    if(house>limit)limit=house;
    energy_density_t q={energy_pulse_spacing(pv,limit),energy_pulse_spacing(grid,limit),
                        energy_pulse_spacing(battery,limit),energy_pulse_spacing(house,limit)};
    /* Round the combined spacing once so equal inputs interleave exactly. */
    if(pv>0&&pv==grid&&!battery&&q.house){
        if(q.house>ENERGY_PULSE_MAX_SPACING/2)q.house=ENERGY_PULSE_MAX_SPACING/2;
        q.grid=q.pv=2*q.house;
    }
    return q;
}

static inline uint32_t energy_grid_shift(energy_flows_t f,uint32_t pv,uint32_t grid,uint32_t house)
{
    return f.pv&&f.grid==ENERGY_FLOW_TO_BUS&&!f.battery&&pv==grid&&grid==2*house?house:0;
}

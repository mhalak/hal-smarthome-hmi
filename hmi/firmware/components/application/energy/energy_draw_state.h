#pragma once
/* What the Energy custom draw shows, and a field-by-field comparison of two such states (#122).
 * Pure: no LVGL. The comparison replaces byte comparisons of two whole-state scratch copies: it reads
 * only displayed values, so padding, pointers and NaN payloads never count as a change. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "energy_overview_model.h"

enum { ENERGY_DRAW_ROWS=12 };
typedef struct { int32_t a,b; uint32_t color; } segment_t;
/* Everything the custom draw needs, copied: input arrays are borrowed. */
typedef struct {
    bool battery,solar,valid_pv,valid_grid,valid_battery,valid_house;
    uint8_t status_pv,status_grid,status_battery,status_house; /* energy_source_status_t */
    energy_flows_t flows;
    /* Pulse spacing per link in px (energy_pulse_spacing): density shows power. */
    uint32_t spacing_pv,spacing_grid,spacing_battery,spacing_house;
    int soc;
    size_t segments;
    segment_t segment[ENERGY_DRAW_ROWS];
    int32_t step;
    int32_t average_y;                  /* absolute plot row, 0 when absent */
    size_t history_points;              /* chart points, right-aligned at Now */
    energy_display_hour_t history[ENERGY_CHART_POINTS];
    uint8_t unit;                       /* energy_unit_mode_t: kW powers or A phase currents */
    int32_t amp_step;                   /* current chart step in A */
    uint32_t fuse_a;
} draw_state_t;

enum {
    ENERGY_DIFF_FULL=1u<<0,         /* topology changes move multiple nodes */
    ENERGY_DIFF_PULSES=1u<<1,       /* pulse spacing of some link changed */
    ENERGY_DIFF_RING=1u<<2,         /* consumer ring segments changed */
    ENERGY_DIFF_CHART_ALL=1u<<3,    /* chart scale or point count changed */
    ENERGY_DIFF_CHART_TAIL=1u<<4,   /* history changed from first_point on */
    ENERGY_DIFF_PV=1u<<5,
    ENERGY_DIFF_GRID=1u<<6,
    ENERGY_DIFF_BATTERY=1u<<7,
    ENERGY_DIFF_LEGEND=1u<<8,
    ENERGY_DIFF_CARD=1u<<9,
    ENERGY_DIFF_PV_PATH=1u<<10,
    ENERGY_DIFF_GRID_PATH=1u<<11,
    ENERGY_DIFF_BATTERY_PATH=1u<<12,
    ENERGY_DIFF_LOAD_PATH=1u<<13
};
typedef struct { uint32_t mask; size_t first_point; } energy_state_diff_t;

static inline bool energy_reading_same(energy_display_reading_t a,energy_display_reading_t b)
{
    if(a.state!=b.state)return false;
    if(a.watts!=a.watts||b.watts!=b.watts)return a.watts!=a.watts&&b.watts!=b.watts;   /* both NaN */
    return a.watts==b.watts;
}
static inline bool energy_hour_same(const energy_display_hour_t *a,const energy_display_hour_t *b)
{
    if(!energy_reading_same(a->pv,b->pv)||!energy_reading_same(a->house,b->house)||
       !energy_reading_same(a->grid,b->grid))return false;
    for(size_t k=0;k<3;k++)if(!energy_reading_same(a->phase[k],b->phase[k]))return false;
    return true;
}
/* Compare two rendered states. mask 0 means nothing visible changed. FULL wins: the caller redraws the
 * whole body and ignores the partial groups. The history is compared over the points in use only. */
static inline energy_state_diff_t energy_draw_state_diff(const draw_state_t *old,const draw_state_t *now)
{
    energy_state_diff_t d={0,0};
    if(!old||!now)return d;
    if(old->battery!=now->battery||old->solar!=now->solar){
        d.mask=ENERGY_DIFF_FULL;
        return d;
    }
    if(old->valid_pv!=now->valid_pv||old->status_pv!=now->status_pv)d.mask|=ENERGY_DIFF_PV;
    if(old->valid_grid!=now->valid_grid||old->status_grid!=now->status_grid)d.mask|=ENERGY_DIFF_GRID;
    if(old->valid_battery!=now->valid_battery||old->status_battery!=now->status_battery||
       old->soc!=now->soc)d.mask|=ENERGY_DIFF_BATTERY;
    if(old->valid_house!=now->valid_house||old->status_house!=now->status_house)d.mask|=ENERGY_DIFF_RING;
    if(old->valid_pv!=now->valid_pv||old->valid_grid!=now->valid_grid||
       old->valid_house!=now->valid_house)d.mask|=ENERGY_DIFF_LEGEND;
    if(old->flows.pv!=now->flows.pv)d.mask|=ENERGY_DIFF_PV_PATH;
    if(old->flows.grid!=now->flows.grid)d.mask|=ENERGY_DIFF_GRID_PATH;
    if(old->flows.battery!=now->flows.battery)d.mask|=ENERGY_DIFF_BATTERY_PATH;
    if(old->flows.house!=now->flows.house)d.mask|=ENERGY_DIFF_LOAD_PATH;
    if(old->unit!=now->unit||old->fuse_a!=now->fuse_a)d.mask|=ENERGY_DIFF_CARD|ENERGY_DIFF_CHART_ALL;
    if(old->spacing_pv!=now->spacing_pv||old->spacing_grid!=now->spacing_grid||
       old->spacing_battery!=now->spacing_battery||old->spacing_house!=now->spacing_house)
        d.mask|=ENERGY_DIFF_PULSES;
    bool ring=old->segments!=now->segments;
    for(size_t i=0;!ring&&i<ENERGY_DRAW_ROWS;i++)
        ring=old->segment[i].a!=now->segment[i].a||old->segment[i].b!=now->segment[i].b||
             old->segment[i].color!=now->segment[i].color;
    if(ring)d.mask|=ENERGY_DIFF_RING;
    if(old->step!=now->step||old->amp_step!=now->amp_step||old->history_points!=now->history_points){
        d.mask|=ENERGY_DIFF_CHART_ALL;
    }else{
        size_t first=0;
        while(first<now->history_points&&first<ENERGY_CHART_POINTS&&
              energy_hour_same(&old->history[first],&now->history[first]))first++;
        if(first<now->history_points&&first<ENERGY_CHART_POINTS){
            d.mask|=ENERGY_DIFF_CHART_TAIL;
            d.first_point=first;
        }
    }
    return d;
}

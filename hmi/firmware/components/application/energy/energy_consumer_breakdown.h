#pragma once
#include <stdint.h>
#include "energy_view_model.h"

/* Do not invent a denominator, normalize inconsistent totals, or assume
 * unknown consumer readings are zero. Unallocated ring space remains neutral.
 */
static inline bool energy_breakdown_available(const energy_display_data_t *d)
{
    if(!d || !d->consumer_boundaries_verified || !d->consumers ||
       !d->consumer_count || !energy_display_valid(d->house) || d->house.watts<=0)
        return false;
    double sum=0;
    for(size_t i=0;i<d->consumer_count;i++){
        energy_display_reading_t r=d->consumers[i].power;
        if(!energy_display_valid(r))continue;
        if(r.watts<0)return false;
        sum+=r.watts;
        if(sum>d->house.watts)return false;
    }
    return true;
}

/* Requires a previously verified breakdown; -1 is unavailable, not zero. */
static inline double energy_consumer_share(const energy_display_data_t *d,size_t i)
{
    if(!d || !d->consumers || i>=d->consumer_count ||
       !energy_display_valid(d->house) || d->house.watts<=0)return -1;
    energy_display_reading_t r=d->consumers[i].power;
    if(!energy_display_valid(r) || r.watts<0 || r.watts>d->house.watts)return -1;
    return r.watts/d->house.watts;
}

static inline int energy_consumer_percent(const energy_display_data_t *d,size_t i)
{
    if(!energy_breakdown_available(d))return -1;
    double fraction=energy_consumer_share(d,i);
    return fraction<0 ? -1 : (int)round(100.0*fraction);
}

static inline uint32_t energy_consumer_color(const char *name)
{
    const uint32_t palette[]={0x49BDE9,0xC295ED,0xE8A15C,0x59AAA5,0xA6A0FA,0xEDC35B};
    uint32_t hash=2166136261u;
    if(name)for(;*name;name++)hash=(hash^(uint8_t)*name)*16777619u;
    return palette[hash%(sizeof palette/sizeof palette[0])];
}

#pragma once
#include "hvac_view_model.h"
#include <stdint.h>

typedef struct {
    const char *name;
    size_t index,count;
    indoor_average_t average;
} indoor_floor_t;
typedef struct { uint32_t fill,text; } indoor_color_t;

/* Same thresholds and colors as shared/design/climate-bands.json.
 * The host test checks each boundary and resolves shared color tokens. */
static inline indoor_color_t indoor_color(hvac_reading_t temperature)
{
    if(!hvac_reading_valid(temperature,-100,100))
        return (indoor_color_t){0x202B37,0xA4B3C1};
    const double t=temperature.value;
    if(t<8)return (indoor_color_t){0x213852,0x93C5FD};
    if(t<15)return (indoor_color_t){0x234453,0x49BDE9};
    if(t<20)return (indoor_color_t){0x204943,0x5EEAD4};
    if(t<22)return (indoor_color_t){0x294C3E,0x65D2A7};
    if(t<24)return (indoor_color_t){0x2D502A,0xA3E879};
    if(t<28)return (indoor_color_t){0x563B2A,0xFB923C};
    if(t<32)return (indoor_color_t){0x512C30,0xFCA5A5};
    return (indoor_color_t){0x421B29,0xFDA4AF};
}

static inline const char *indoor_floor_key(const indoor_zone_t *zone)
{
    return zone->floor?zone->floor:"";
}

/* Use manifest order and the same first occurrence rule as indoor_average.
 * The returned name borrows snapshot storage for this render only. */
static inline indoor_floor_t indoor_floor_select(const indoor_zone_t *z,size_t n,
                                                const char *selected,int step)
{
    indoor_floor_t f={.average={0,0,NAN}};
    const char *first=NULL,*last=NULL,*previous=NULL,*next=NULL;
    for(size_t i=0;z&&i<n;i++){
        if(!indoor_zone_unique(z,i))continue;
        const char *key=indoor_floor_key(&z[i]);
        bool seen=false;
        for(size_t j=0;j<i;j++){
            if(!strcmp(indoor_floor_key(&z[j]),key)&&indoor_zone_unique(z,j)){
                seen=true;
                break;
            }
        }
        if(seen)continue;
        if(!first)first=key;
        if(f.name&&!next)next=key;
        if(selected&&!strcmp(key,selected)){
            f.name=key;
            f.index=f.count;
            previous=last;
        }
        last=key;
        f.count++;
    }
    if(!first)return f;
    if(!f.name)f.name=first;
    else if(step>0){
        f.name=next?next:first;
        f.index=(f.index+1)%f.count;
    }else if(step<0){
        f.name=previous?previous:last;
        f.index=f.index?f.index-1:f.count-1;
    }
    double sum=0;
    for(size_t i=0;i<n;i++){
        if(strcmp(indoor_floor_key(&z[i]),f.name)||!indoor_zone_unique(z,i))continue;
        f.average.total++;
        if(hvac_reading_valid(z[i].temperature,-100,100)){
            f.average.valid++;
            sum+=z[i].temperature.value;
        }
    }
    if(f.average.valid)f.average.celsius=sum/f.average.valid;
    return f;
}

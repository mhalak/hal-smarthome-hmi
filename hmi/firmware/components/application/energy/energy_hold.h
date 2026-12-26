#pragma once
#include "energy_view_model.h"
#include <string.h>

/* LVGL owns this copy. Pointers borrowed from the registry reader must
 * never outlive a read, and saved readings must never feed chart history. */
typedef struct {
    energy_display_data_t last;
    energy_display_consumer_t loads[8];
    char names[8][64];
} energy_hold_t;

/* Zero hides the warning, 15..60 is the last sample age, 61 is offline. */
static inline unsigned energy_hold_apply(energy_hold_t *h,energy_display_data_t *d,uint64_t now)
{
    if(d->has_sample && d->received_ms<=now){
        h->last=*d;
        h->last.consumers=NULL;
        h->last.consumer_count=0;
        h->last.history=NULL;
        h->last.history_weights=NULL;
        h->last.history_count=0;
        h->last.events=NULL;
        if(d->consumers && d->consumer_count<=8){
            for(size_t i=0;i<d->consumer_count;i++){
                const char *name=d->consumers[i].name;
                snprintf(h->names[i],sizeof h->names[i],"%s",name?name:"");
                h->loads[i]=(energy_display_consumer_t){h->names[i],d->consumers[i].power};
            }
            h->last.consumer_count=d->consumer_count;
            h->last.consumers=h->loads;
        }
    }else if(!d->expired || !h->last.has_sample || now<h->last.received_ms){
        /* Missing or malformed updates supersede prior readings immediately. */
        h->last.has_sample=false;
        return 0;
    }
    const uint64_t age=now-h->last.received_ms;
    if(age>60000)return 61;
    if(d->expired)*d=h->last;
    d->delayed=age>=15000;
    return d->delayed?(unsigned)(age/1000):0;
}

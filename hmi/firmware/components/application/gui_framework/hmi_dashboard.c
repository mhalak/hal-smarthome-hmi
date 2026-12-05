#include "hmi_dashboard.h"
#include <string.h>

void hmi_dashboard_init(hmi_dashboard_registry_t *r)
{
    if(!r)return;
    memset(r,0,sizeof *r);
    r->active=HMI_DASHBOARD_NONE;
}
bool hmi_dashboard_register(hmi_dashboard_registry_t *r,const hmi_dashboard_t *d)
{
    if(!r||!d||!d->id||!*d->id||!d->create||!d->activate||
       r->state!=HMI_DASHBOARD_REGISTERING||r->count>=HMI_DASHBOARD_MAX)return false;
    for(size_t i=0;i<r->count;i++)if(!strcmp(r->items[i].id,d->id))return false;
    r->items[r->count++]=*d;
    return true;
}
bool hmi_dashboard_start(hmi_dashboard_registry_t *r)
{
    if(!r||!r->count||r->state==HMI_DASHBOARD_FAILED)return false;
    if(r->state==HMI_DASHBOARD_READY)return true;
    for(size_t i=0;i<r->count;i++){
        if(!r->items[i].create(r->items[i].context)){
            r->state=HMI_DASHBOARD_FAILED;
            return false;
        }
    }
    r->state=HMI_DASHBOARD_READY;
    return true;
}
void hmi_dashboard_hide(hmi_dashboard_registry_t *r)
{
    if(!r||r->state!=HMI_DASHBOARD_READY||r->active>=r->count)return;
    const hmi_dashboard_t *d=&r->items[r->active];
    r->active=HMI_DASHBOARD_NONE;
    if(d->deactivate)d->deactivate(d->context);
}
bool hmi_dashboard_show(hmi_dashboard_registry_t *r,size_t page)
{
    if(!r||r->state!=HMI_DASHBOARD_READY||page>=r->count)return false;
    if(r->active==page)return true;
    hmi_dashboard_hide(r);
    r->active=page;
    const hmi_dashboard_t *d=&r->items[page];
    d->activate(d->context);
    return true;
}
void hmi_dashboard_update(hmi_dashboard_registry_t *r,uint32_t now)
{
    if(!r||r->state!=HMI_DASHBOARD_READY||r->active>=r->count)return;
    const hmi_dashboard_t *d=&r->items[r->active];
    if(d->update)d->update(d->context,now);
}
void hmi_dashboard_dismiss_details(hmi_dashboard_registry_t *r)
{
    if(!r||r->state!=HMI_DASHBOARD_READY)return;
    for(size_t i=0;i<r->count;i++){
        const hmi_dashboard_t *d=&r->items[i];
        if(d->dismiss_details)d->dismiss_details(d->context);
    }
}
size_t hmi_dashboard_count(const hmi_dashboard_registry_t *r){return r?r->count:0;}
size_t hmi_dashboard_active(const hmi_dashboard_registry_t *r)
{
    return r&&r->state==HMI_DASHBOARD_READY?r->active:HMI_DASHBOARD_NONE;
}
const char *hmi_dashboard_id(const hmi_dashboard_registry_t *r,size_t page)
{
    return r&&page<r->count?r->items[page].id:NULL;
}
hmi_dashboard_state_t hmi_dashboard_state(const hmi_dashboard_registry_t *r)
{
    return r?r->state:HMI_DASHBOARD_FAILED;
}

#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <math.h>
#include <string.h>

/* Static topology is deliberately independent of measured values and control.
 * A branch is an ordered, documented path; shared assets retain one stable ID.
 * CT meter associations refer to a monitored conductor/asset, not a series node. */
typedef enum { CAB_ANY=0,CAB_PHASE,CAB_RCD,CAB_BREAKER,CAB_RELAY,CAB_METER,CAB_LOAD } cab_type_t;
typedef enum { CAB_UNKNOWN=0,CAB_CONFIRMED,CAB_UNVERIFIED,CAB_ABSENT } cab_mapping_t;
typedef enum { CAB_MISSING=0,CAB_VALID,CAB_STALE,CAB_INVALID,CAB_UNSUPPORTED } cab_quality_t;
typedef struct { cab_quality_t quality;double value; } cab_reading_t;
typedef struct {
    const char *id,*label,*alias,*location;
    cab_type_t type;
} cab_asset_t;
typedef struct { const char *id;cab_type_t type;cab_mapping_t mapping; } cab_step_t;
typedef struct { const char *meter_id,*monitored_id;cab_mapping_t mapping; } cab_meter_link_t;
typedef struct {
    const char *id;
    const cab_step_t *steps;size_t step_count;
    const cab_meter_link_t *ct;size_t ct_count;
    cab_mapping_t mapping;
} cab_branch_t;
typedef struct {
    const char *revision;cab_mapping_t mapping;
    const cab_asset_t *assets;size_t asset_count;
    const cab_branch_t *branches;size_t branch_count;
} cab_inventory_t;
typedef struct {
    const char *id;
    cab_quality_t relay_quality;bool relay_on;
    cab_reading_t power,voltage,current,energy;
} cab_asset_live_t;
typedef struct {
    const cab_inventory_t *inventory;
    const cab_asset_live_t *live;size_t live_count;
    cab_reading_t cabinet_temperature;
    cab_quality_t connection_quality;bool connected;
    bool simulated;
} cab_display_data_t;

static inline bool cab_nonempty(const char *s){return s&&*s;}
static inline bool cab_id_eq(const char *a,const char *b){return a&&b&&strcmp(a,b)==0;}
static inline bool cab_type_valid(cab_type_t t){return t>=CAB_PHASE&&t<=CAB_LOAD;}
static inline bool cab_mapping_known(cab_mapping_t q){return q==CAB_CONFIRMED||q==CAB_UNVERIFIED;}
static inline const cab_asset_t *cab_find(const cab_inventory_t *inv,const char *id)
{
    if(!inv||!inv->assets||!cab_nonempty(id))return NULL;
    const cab_asset_t *found=NULL;
    for(size_t i=0;i<inv->asset_count;i++)
        if(cab_id_eq(inv->assets[i].id,id)){
            if(found)return NULL;
            found=&inv->assets[i];
        }
    return found;
}
static inline bool cab_branch_has_step(const cab_branch_t *b,const char *id)
{
    for(size_t i=0;b&&b->steps&&i<b->step_count;i++)
        if(cab_id_eq(b->steps[i].id,id))return true;
    return false;
}
static inline bool cab_branch_has_ct(const cab_branch_t *b,const char *id)
{
    for(size_t i=0;b&&b->ct&&i<b->ct_count;i++)
        if(cab_id_eq(b->ct[i].meter_id,id))return true;
    return false;
}
static inline bool cab_branch_contains(const cab_branch_t *b,const char *id)
{
    return cab_branch_has_step(b,id)||cab_branch_has_ct(b,id);
}
static inline bool cab_inventory_valid(const cab_inventory_t *inv)
{
    if(!inv||!cab_nonempty(inv->revision)||!cab_mapping_known(inv->mapping)||
       !inv->assets||!inv->asset_count||(inv->branch_count&&!inv->branches))return false;
    for(size_t i=0;i<inv->asset_count;i++){
        const cab_asset_t *a=&inv->assets[i];
        if(!cab_nonempty(a->id)||!cab_nonempty(a->label)||!cab_type_valid(a->type)||cab_find(inv,a->id)!=a)return false;
    }
    for(size_t i=0;i<inv->branch_count;i++){
        const cab_branch_t *b=&inv->branches[i];
        if(!cab_nonempty(b->id)||!cab_mapping_known(b->mapping)||!b->steps||!b->step_count||
           (b->ct_count&&!b->ct))return false;
        for(size_t j=0;j<i;j++)if(cab_id_eq(b->id,inv->branches[j].id))return false;
        for(size_t j=0;j<b->step_count;j++){
            const cab_step_t *s=&b->steps[j];
            if(!cab_type_valid(s->type))return false;
            if(s->mapping==CAB_ABSENT||s->mapping==CAB_UNKNOWN){if(s->id)return false;continue;}
            if(!cab_mapping_known(s->mapping))return false;
            const cab_asset_t *a=cab_find(inv,s->id);
            if(!a||a->type!=s->type)return false;
            for(size_t k=0;k<j;k++)if(cab_id_eq(s->id,b->steps[k].id))return false;
        }
        for(size_t j=0;j<b->ct_count;j++){
            const cab_meter_link_t *m=&b->ct[j];
            const cab_asset_t *meter=cab_find(inv,m->meter_id);
            const cab_asset_t *anchor=cab_find(inv,m->monitored_id);
            if(!cab_mapping_known(m->mapping)||!meter||meter->type!=CAB_METER||!anchor||
               !cab_branch_has_step(b,m->monitored_id)||cab_branch_has_step(b,m->meter_id))return false;
            for(size_t k=0;k<j;k++)if(cab_id_eq(m->meter_id,b->ct[k].meter_id)&&
                cab_id_eq(m->monitored_id,b->ct[k].monitored_id))return false;
        }
    }
    return true;
}
static inline size_t cab_meter_branch_count(const cab_inventory_t *inv,const char *id)
{
    const cab_asset_t *a=cab_find(inv,id);size_t count=0;
    if(!a||a->type!=CAB_METER)return 0;
    for(size_t i=0;inv->branches&&i<inv->branch_count;i++)
        if(cab_branch_contains(&inv->branches[i],id))count++;
    return count;
}
/* ASCII case folding for electrical designations. Non-ASCII UTF-8 bytes are
 * matched literally; full Unicode normalization belongs in the inventory exporter. */
static inline unsigned char cab_fold(unsigned char c){return c>='A'&&c<='Z'?(unsigned char)(c-'A'+'a'):c;}
static inline int cab_text_match(const char *s,const char *q)
{
    if(!s||!q||!*q)return 0;
    for(const char *p=s;*p;p++){
        const char *a=p,*b=q;
        while(*a&&*b&&cab_fold((unsigned char)*a)==cab_fold((unsigned char)*b)){a++;b++;}
        if(!*b)return p==s&&!*a?2:1;
    }
    return 0;
}
static inline int cab_match(const cab_asset_t *a,const char *q,cab_type_t filter)
{
    if(!a||(filter!=CAB_ANY&&a->type!=filter))return 0;
    if(!q||!*q)return 1;
    int score=0;
    const char *fields[]={a->id,a->label,a->alias,a->location};
    for(size_t i=0;i<sizeof fields/sizeof fields[0];i++){
        const int n=cab_text_match(fields[i],q);
        if(n>score)score=n;
    }
    return score;
}
static inline bool cab_reading_valid(cab_reading_t r,double min,double max)
{
    return r.quality==CAB_VALID&&isfinite(r.value)&&r.value>=min&&r.value<=max;
}
static inline const cab_asset_live_t *cab_live_find(const cab_display_data_t *d,const char *id)
{
    const cab_asset_live_t *found=NULL;
    for(size_t i=0;d&&d->live&&i<d->live_count;i++)
        if(cab_id_eq(d->live[i].id,id)){
            if(found)return NULL;
            found=&d->live[i];
        }
    return found;
}
static inline bool cab_relay_known(const cab_asset_live_t *l){return l&&l->relay_quality==CAB_VALID;}

#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Immutable, flash-backed index. No GPIO state or command bindings. */
typedef enum { CAB_UNSET, CAB_NO, CAB_YES } cab_answer_t;
typedef enum { CI_PHASE, CI_RCD, CI_BREAKER, CI_METER, CI_RELAY, CI_INPUT, CI_OUTPUT,
               CI_WINDOW, CI_BLIND, CI_LIGHT, CI_PUMP, CI_SOCKET, CI_VALVE, CI_GENERIC,
               CI_SPARE, CI_UNKNOWN, CI_SUPPLY } cab_icon_t;
typedef enum { CAB_F_ALL, CAB_F_INPUT, CAB_F_OUTPUT, CAB_F_RELAY, CAB_F_RCD, CAB_F_BREAKER,
               CAB_F_METER, CAB_F_UNMETERED, CAB_F_LIGHT, CAB_F_MOTOR, CAB_F_WARNING,
               CAB_F_SPARE, CAB_F_ADDRESS, CAB_F_LINKED, CAB_F_ISSUE, CAB_F_COUNT } cab_filter_t;

typedef struct {
    const char *id, *address, *name, *room, *location, *terms;
    const char *relay, *phase, *fid, *breaker, *meter, *rating, *warning, *note, *source;
    const char *supply,*voltage;
    const char *const *links;
    size_t link_count;
    const char *details; /* additional exported metadata, wrapped in the popup */
    cab_icon_t icon;
    cab_answer_t metered, ups;
    bool input, spare, address_only, motor, light, issue, no_protection, no_fid, no_breaker;
} cab_record_t;

typedef struct {
    const char *revision;
    const cab_record_t *rows;
    size_t count;
    const char *const *rooms;
    size_t room_count;
} cab_catalog_t;

typedef struct {
    cab_icon_t icon;
    const char *label,*id;
} cab_stage_t;

/* A null ID reserves a position in the drawing only. Keep the missing value
 * out of lookup, filter and grouping keys. Signal-only I/O has no supply. */
enum { CAB_STAGES=5, CAB_MAX_RECORDS=1024 };
typedef struct { cab_icon_t kind; const char *id; } cab_scope_t;

static inline unsigned cab_supply(const cab_record_t *r,cab_stage_t path[CAB_STAGES])
{
    unsigned n=0;
    if(r->input || (!r->relay && !r->breaker && !r->voltage && !r->phase && !r->fid))return 0;
    path[n++]=(cab_stage_t){CI_PHASE,"Phase",r->phase};
    if(!r->no_protection && !r->no_fid)path[n++]=(cab_stage_t){CI_RCD,"RCD",r->fid};
    if(!r->no_protection && !r->no_breaker)path[n++]=(cab_stage_t){CI_BREAKER,"Breaker",r->breaker};
    if(r->meter)path[n++]=(cab_stage_t){CI_METER,"Meter",r->meter};
    if(r->voltage)path[n++]=(cab_stage_t){CI_SUPPLY,"Supply",r->supply};
    return n;
}

static inline bool cab_same_field(const char *a,const char *b)
{
    return a==b || (a && b && !strcmp(a,b));
}

static inline const char *cab_key(const cab_record_t *r,cab_icon_t kind)
{
    switch(kind){
    case CI_PHASE:return r->phase;
    case CI_RCD:return r->fid;
    case CI_BREAKER:return r->breaker;
    case CI_SUPPLY:return r->supply;
    case CI_METER:return cab_same_field(r->meter,"Meter")?NULL:r->meter;
    case CI_RELAY:return r->relay;
    default:return NULL;
    }
}

static inline bool cab_under(const cab_record_t *r,cab_scope_t scope)
{
    return scope.id && !r->input && cab_same_field(scope.id,cab_key(r,scope.kind));
}

/* Distinct documented children across the export. Unknown IDs and shared
 * Modbus modules never establish a supply relationship. */
static inline size_t cab_children(const cab_catalog_t *cat,const cab_record_t *r,cab_icon_t kind)
{
    const cab_scope_t parent={kind,cab_key(r,kind)};
    if(!parent.id)return 0;
    const cab_icon_t child=kind==CI_PHASE?CI_RCD:kind==CI_RCD?CI_BREAKER:CI_RELAY;
    size_t count=0;
    for(size_t i=0;i<cat->count;i++){
        const cab_record_t *v=cat->rows+i;
        const char *key=cab_key(v,child);
        if(!key || !cab_under(v,parent))continue;
        if(child==CI_RELAY){count++;continue;} /* Unique by contract. */
        size_t j=0;
        for(;j<i;j++){
            const cab_record_t *other=cat->rows+j;
            if(cab_same_field(key,cab_key(other,child)) && cab_under(other,parent))break;
        }
        if(j==i)count++;
    }
    return count;
}

/* Retain only shared upstream information. A group never inherits the
 * first result's load, address, name or warning. */
static inline cab_record_t cab_group(const cab_catalog_t *cat,cab_scope_t scope)
{
    cab_record_t out={0};
    bool first=true;
    for(size_t i=0;i<cat->count;i++){
        const cab_record_t *v=cat->rows+i;
        if(!cab_under(v,scope))continue;
        if(first){
            out.phase=v->phase;
            if(scope.kind!=CI_PHASE)out.fid=v->fid;
            if(scope.kind!=CI_PHASE && scope.kind!=CI_RCD)out.breaker=v->breaker;
            if(scope.kind==CI_METER || scope.kind==CI_SUPPLY)out.meter=v->meter;
            if(scope.kind==CI_SUPPLY){out.supply=v->supply;out.voltage=v->voltage;}
            out.no_fid=v->no_fid || v->no_protection;
            out.no_breaker=v->no_breaker || v->no_protection;
            first=false;
        }else{
            if(!cab_same_field(out.phase,v->phase))out.phase=NULL;
            if(!cab_same_field(out.fid,v->fid))out.fid=NULL;
            if(!cab_same_field(out.breaker,v->breaker))out.breaker=NULL;
            if(!cab_same_field(out.meter,v->meter))out.meter=NULL;
            if(out.voltage && !cab_same_field(out.voltage,v->voltage))out.voltage="?";
            out.no_fid&=v->no_fid || v->no_protection;
            out.no_breaker&=v->no_breaker || v->no_protection;
        }
    }
    return out;
}

static inline const cab_record_t *cab_lookup(const cab_catalog_t *cat,const char *id)
{
    if(cat && id)for(size_t i=0;i<cat->count;i++)
        if(strcmp(cat->rows[i].id,id)==0)return cat->rows+i;
    return NULL;
}

static inline bool cab_filter(const cab_record_t *v,cab_filter_t f,const char *room)
{
    if(room && strcmp(v->room?v->room:"",room))return false;
    switch(f){
    case CAB_F_ALL:return true;
    case CAB_F_INPUT:return v->input;
    case CAB_F_OUTPUT:return !v->input && v->address;
    case CAB_F_RELAY:return v->relay!=NULL;
    case CAB_F_RCD:return v->fid!=NULL;
    case CAB_F_BREAKER:return v->breaker!=NULL;
    case CAB_F_METER:return v->metered==CAB_YES;
    case CAB_F_UNMETERED:return v->metered==CAB_NO;
    case CAB_F_LIGHT:return v->light;
    case CAB_F_MOTOR:return v->motor;
    case CAB_F_WARNING:return v->warning!=NULL;
    case CAB_F_SPARE:return v->spare;
    case CAB_F_ADDRESS:return v->address_only;
    case CAB_F_LINKED:return v->input && v->link_count;
    case CAB_F_ISSUE:return v->issue;
    default:return false;
    }
}

/* The split keyboard is ASCII. The exporter folds accented aliases too. */
static inline void cab_normalize(char *out,size_t cap,const char *s)
{
    size_t n=0;
    for(const unsigned char *p=(const unsigned char *)s;p && *p && n+1<cap;p++){
        unsigned char c=*p;
        if(c==0xc4 && (p[1]==0x86 || p[1]==0x87 || p[1]==0x8c || p[1]==0x8d)){c='c';p++;}
        else if(c==0xc4 && (p[1]==0x90 || p[1]==0x91)){c='d';p++;}
        else if(c==0xc5 && (p[1]==0xa0 || p[1]==0xa1)){c='s';p++;}
        else if(c==0xc5 && (p[1]==0xbd || p[1]==0xbe)){c='z';p++;}
        if(c=='_' || c=='-' || c=='.' || c=='/')continue;
        out[n++]=(char)(c>='A'&&c<='Z'?c+32:c);
    }
    out[n]=0;
}
static inline int cab_rank(const cab_record_t *v,const char *query)
{
    char q[193],id[65];
    cab_normalize(q,sizeof q,query);
    if(!q[0])return 1;
    const char *codes[]={v->id,v->address,v->breaker,v->fid};
    for(size_t i=0;i<4;i++){
        cab_normalize(id,sizeof id,codes[i]);
        if(!strcmp(q,id))return 2;
    }
    for(char *p=q;*p;){
        char *end=strchr(p,' ');
        if(end)*end=0;
        if(*p && !strstr(v->terms,p))return 0;
        if(!end)break;
        p=end+1;
    }
    return 1;
}
static inline size_t cab_start(size_t offset,size_t visible,size_t count)
{
    if(count<=visible || !visible)return 0;
    return offset<count-visible?offset:count-visible;
}

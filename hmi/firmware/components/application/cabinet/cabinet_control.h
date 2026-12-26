#pragma once
#include "cabinet_catalog.h"
#include "../gui_framework/cabinet_commands.h"

static inline bool cab_positive(const char **cursor,unsigned limit)
{
    const char *s=*cursor;
    if(*s<'1' || *s>'9')return false;
    unsigned n=0;
    do{
        unsigned digit=(unsigned)(*s++-'0');
        if(n>(limit-digit)/10)return false;
        n=n*10+digit;
    }while(*s>='0' && *s<='9');
    *cursor=s;
    return true;
}

/* This only verifies a concrete, unambiguous record. No imported field
 * grants permission to energize a physical output. */
static inline bool cab_relay_target(const cab_record_t *r)
{
    if(!r || r->input || r->spare || r->warning ||
       !r->address || !r->relay || !r->id || strcmp(r->id,r->relay))return false;
    const char *id=r->relay,*s=r->address;
    if(*id++!='R' || *id<'1' || *id>'9')return false;
    while(*id>='0' && *id<='9')id++;
    return !*id && *s++=='S' && cab_positive(&s,247) && *s++=='/' &&
           *s++=='O' && cab_positive(&s,65535) && !*s;
}

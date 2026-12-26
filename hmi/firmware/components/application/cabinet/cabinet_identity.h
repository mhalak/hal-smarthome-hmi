#pragma once
#include "cabinet_catalog.h"
#include <stdio.h>

/* Parse the entire number without accepting signs, leading zeroes or aliases. */
static inline uint16_t cab_decimal(const char **at)
{
    const char *s=*at;
    if(!s||*s<'1'||*s>'9')return 0;
    uint32_t v=0;
    do{
        v=10*v+(unsigned)(*s++-'0');
        if(v>UINT16_MAX)return 0;
    }while(*s>='0'&&*s<='9');
    *at=s;
    return (uint16_t)v;
}

static inline uint16_t cab_relay_number(const char *text)
{
    if(!text||*text!='R')return 0;
    ++text;
    uint16_t id=cab_decimal(&text);
    return *text?0:id;
}

/* Once per inventory. Reuse the list's sort buffers before repainting the rows. */
static inline bool cab_map_identity(const cab_catalog_t *site,uint16_t *order,uint32_t *result)
{
    if(!site||!order||!result||!site->rows||site->count>CAB_MAX_RECORDS)return false;
    size_t n=0;
    for(size_t i=0;i<site->count;++i){
        uint16_t id=cab_relay_number(site->rows[i].relay);
        if(!id)continue;
        size_t j=n;
        while(j){
            uint16_t prev=cab_relay_number(site->rows[order[j-1]].relay);
            if(id==prev)return false;
            if(id>prev)break;
            order[j]=order[j-1];
            --j;
        }
        order[j]=(uint16_t)i;
        ++n;
    }
    uint32_t crc=UINT32_MAX;
    for(size_t i=0;i<n;++i){
        const cab_record_t *r=site->rows+order[i];
        const char *s=r->address;
        unsigned slave=0,output=0;
        if(s&&*s){
            if(*s++!='S')return false;
            slave=cab_decimal(&s);
            if(!slave||slave>247||*s++!='/'||*s++!='O')return false;
            output=cab_decimal(&s);
            if(!output||*s)return false;
        }
        char line[24];
        int len=snprintf(line,sizeof line,"%s,%u,%u\n",r->relay,slave,output);
        if(len<=0||len>=(int)sizeof line)return false;
        for(int j=0;j<len;++j){
            crc^=(uint8_t)line[j];
            for(int bit=0;bit<8;++bit)crc=(crc>>1)^((crc&1)?0xedb88320u:0u);
        }
    }
    *result=~crc;
    return true;
}

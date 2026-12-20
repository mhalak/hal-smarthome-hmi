#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#define WATER_BUTTON_TOPIC "hmi/water/disarm_button"

static inline bool water_button_format(char *out,size_t cap,const uint8_t id[16],
                                       uint32_t ms,int64_t utc,bool release)
{
    if(!out || !id || utc<=0 || ms>=5750 || (ms>=5000 && ms<5200) || (release && ms<5200))
        return false;
    static const char hex[]="0123456789abcdef";
    char key[33]={0};
    for(unsigned i=0;i<16;i++){
        key[i*2]=hex[id[i]>>4];
        key[i*2+1]=hex[id[i]&15];
    }
    const char *phase=release?"release":ms==0?"press":ms<5000?"hold":"complete";
    const int n=snprintf(out,cap,
        "{\"v\":1,\"id\":\"%s\",\"state\":\"%s\",\"phase\":\"%s\",\"ms\":%u,\"ts_ms\":%lld}",
        key,release?"OFF":"ON",phase,(unsigned)ms,(long long)utc);
    return n>0 && (size_t)n<cap;
}

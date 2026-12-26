#pragma once
#include "gmr_cabinet.h"
#include <string.h>

/* One unretained MQTT message = the same twenty big-endian words as RTU,
 * without a unit address, function code, length or CRC. */
enum { CABINET_BYTES=2*GMR_CABINET_WORDS };
static inline void cabinet_pack(uint8_t *dst,const uint16_t *src)
{
    for(unsigned i=0;i<GMR_CABINET_WORDS;i++){
        dst[2*i]=(uint8_t)(src[i]>>8);
        dst[2*i+1]=(uint8_t)src[i];
    }
}

static inline bool cabinet_receive(gmr_t *registry,const uint8_t *src,size_t len,
                                   bool retained,bool alive,uint64_t now)
{
    if(!alive || retained || !src || len!=CABINET_BYTES)return false;
    uint16_t words[GMR_CABINET_WORDS];
    for(unsigned i=0;i<GMR_CABINET_WORDS;i++)
        words[i]=(uint16_t)(((uint16_t)src[2*i]<<8)|src[2*i+1]);
    return gmr_cabinet_feedback(registry,words,now);
}

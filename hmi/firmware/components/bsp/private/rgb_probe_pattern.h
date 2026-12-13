#pragma once
#include <stdint.h>

/* RGB565. A wrapped image moves a solid edge to the opposite end. The
 * left strip encodes the physical row in binary (least significant bit
 * first). A diagonal makes a partial-line jump visible inside the grid. */
static inline uint16_t rgb_probe_pixel(unsigned x,unsigned y)
{
    if(y<8)return 0x07e0;
    if(y>=472)return 0xf800;
    if(x<8)return 0x07ff;
    if(x>=792)return 0xffe0;
    if(x>=16 && x<70)return (y & (1u<<((x-16)/6))) ? 0xffff : 0;
    if(x==400 || y==240)return 0xffff;
    if(x>=120+y && x<124+y)return 0xf81f;
    if(x%80==0 || y%40==0)return 0x8410;
    return ((x/80+y/40)&1u) ? 0x18e3 : 0x3186;
}

static inline void rgb_probe_fill(uint16_t *first,uint16_t *second)
{
    for(unsigned y=0;y<480;y++)
        for(unsigned x=0;x<800;x++){
            unsigned i=y*800+x;
            first[i]=second[i]=rgb_probe_pixel(x,y);
        }
}

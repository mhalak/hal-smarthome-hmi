#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Conservative bounding boxes of the Energy drawing primitives, to reject what cannot show in the area
 * being drawn before an LVGL draw descriptor is built (#117). All coordinates are inclusive pixels in the
 * same space as the layer clip area. A box may be larger than the painted pixels (round caps, antialiasing
 * margin, borders) but never smaller, so culling cannot change the output. */
typedef struct { int32_t x1,y1,x2,y2; } energy_box_t;

static inline bool energy_box_hits(const energy_box_t *clip,int32_t x1,int32_t y1,int32_t x2,int32_t y2)
{
    if(x1>x2){const int32_t t=x1;x1=x2;x2=t;}
    if(y1>y2){const int32_t t=y1;y1=y2;y2=t;}
    return x1<=clip->x2&&x2>=clip->x1&&y1<=clip->y2&&y2>=clip->y1;
}
static inline energy_box_t energy_box_pad(int32_t x1,int32_t y1,int32_t x2,int32_t y2,int32_t pad)
{
    if(x1>x2){const int32_t t=x1;x1=x2;x2=t;}
    if(y1>y2){const int32_t t=y1;y1=y2;y2=t;}
    return (energy_box_t){x1-pad,y1-pad,x2+pad,y2+pad};
}
/* Round-capped line: half the width as cap radius plus one pixel of antialiasing, rounded up. */
static inline energy_box_t energy_line_box(int32_t x1,int32_t y1,int32_t x2,int32_t y2,int32_t width)
{
    return energy_box_pad(x1,y1,x2,y2,(width+1)/2+1);
}
/* Arc or circle: `radius` is the outer edge. */
static inline energy_box_t energy_arc_box(int32_t cx,int32_t cy,int32_t radius)
{
    return energy_box_pad(cx,cy,cx,cy,radius+2);
}
/* Rectangle area (inclusive corners); the border is drawn inside, one pixel of margin for antialiasing. */
static inline energy_box_t energy_rect_box(int32_t x1,int32_t y1,int32_t x2,int32_t y2,int32_t border)
{
    return energy_box_pad(x1,y1,x2,y2,(border>0?border:0)+1);
}
static inline energy_box_t energy_triangle_box(int32_t x0,int32_t y0,int32_t x1,int32_t y1,int32_t x2,int32_t y2)
{
    int32_t lx=x0<x1?x0:x1,hx=x0<x1?x1:x0,ly=y0<y1?y0:y1,hy=y0<y1?y1:y0;
    if(x2<lx)lx=x2;
    if(x2>hx)hx=x2;
    if(y2<ly)ly=y2;
    if(y2>hy)hy=y2;
    return energy_box_pad(lx,ly,hx,hy,2);
}

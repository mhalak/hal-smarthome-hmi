#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "geometry.h"
#include "hmi_rgb_scan.h"
#include "hmi_timeline.h"

_Static_assert(EXAMPLE_LCD_PIXEL_CLOCK_HZ==16000000,"PCLK");
_Static_assert(EXAMPLE_RGB_BOUNCE_LINES==20 && EXAMPLE_RGB_BOUNCE_PIXELS==16000,"pixels");
_Static_assert(EXAMPLE_RGB_BOUNCE_PIXELS*EXAMPLE_RGB_BIT_PER_PIXEL/8==32000,"bytes");
_Static_assert(EXAMPLE_RGB_EOF_PER_FRAME==24,"DMA EOFs");

int busy;
hmi_rgb_scan_t hmi_rgb_scan;
static int64_t now;
int64_t esp_timer_get_time(void){return now;}

int main(void)
{
    hmi_event_t e;
    assert(!hmi_timeline_pop(&e));
    hmi_rgb_scan.anomaly=hmi_timeline_rgb;
    hmi_rgb_scan_note(3,24);
    hmi_rgb_scan_note(0,24);
    hmi_rgb_scan_note(24,24);
    hmi_timeline_refresh(now,500,1,false,400);
    assert(!hmi_timeline_pop(&e));

    now=INT64_C(4300000000); /* past the 32-bit microsecond wrap */
    hmi_timeline_page("Energy");
    hmi_timeline_page("Energy");
    uint64_t start=hmi_timeline_begin();
    now+=25;
    hmi_timeline_span(HMI_EVT_SLOT,start,1,1);
    now+=100;
    hmi_rgb_scan_note(23,24);
    now+=1000;
    hmi_timeline_span(HMI_EVT_HISTORY,start,2048,0);
    hmi_timeline_refresh(now,1200,2,false,400);
    hmi_timeline_refresh(now,1300,3,false,400);
    hmi_timeline_page("Water");
    hmi_timeline_refresh(now,49000,4,true,400);

    assert(hmi_timeline_pop(&e) && e.kind==HMI_EVT_PAGE && e.id==1 && e.us==start);
    assert(hmi_timeline_pop(&e) && e.kind==HMI_EVT_SLOT && e.dur_us==25);
    assert(hmi_timeline_pop(&e) && e.kind==HMI_EVT_RGB && e.id==3 && e.us==start+125);
    assert(e.seq==4 && e.a==23 && e.b==24 && !strcmp(e.page,"Energy"));
    assert(hmi_timeline_pop(&e) && e.kind==HMI_EVT_HISTORY && e.dur_us==1125 && e.a==2048);
    assert(hmi_timeline_pop(&e) && e.kind==HMI_EVT_REFRESH && e.seq==2 && !e.a);
    assert(hmi_timeline_pop(&e) && e.kind==HMI_EVT_PAGE && !strcmp(e.page,"Water"));
    assert(hmi_timeline_pop(&e) && e.kind==HMI_EVT_REFRESH && e.seq==4 && e.a && e.b==400 && e.dur_us==49000);
    assert(!hmi_timeline_pop(&e) && !hmi_timeline_dropped());

    hmi_timeline_span(HMI_EVT_PAINT,now,0,700);
    hmi_timeline_span(HMI_EVT_PAINT,now,50,650);
    assert(hmi_timeline_pop(&e) && e.kind==HMI_EVT_PAINT && e.a==0);
    assert(!hmi_timeline_pop(&e));
    now+=10000;
    hmi_timeline_span(HMI_EVT_PAINT,now-10000,1,699);
    assert(hmi_timeline_pop(&e) && e.a==1);
    hmi_rgb_scan_note(25,24);
    hmi_timeline_span(HMI_EVT_PAINT,now-5,2,698);
    assert(hmi_timeline_pop(&e) && e.kind==HMI_EVT_RGB);
    assert(hmi_timeline_pop(&e) && e.kind==HMI_EVT_PAINT && e.a==2);
    assert(!hmi_timeline_pop(&e));
    busy=1;
    hmi_rgb_scan_note(25,24);
    busy=0;
    assert(hmi_rgb_scan.bad==3 && hmi_timeline_dropped()==1);
    /* Sustained overload must preserve FIFO order and leave room for RGB. */
    for(unsigned i=0;i<100;i++)hmi_timeline_span(HMI_EVT_UI,start,i,0);
    for(unsigned i=0;i<100;i++)hmi_rgb_scan_note(0,24);
    unsigned n=0,rgb=0;
    while(hmi_timeline_pop(&e)){
        if(e.kind==HMI_EVT_RGB)rgb++;
        else assert(!rgb && e.a==n);
        n++;
    }
    assert(n>rgb && rgb && n+ hmi_timeline_dropped()==201);
    hmi_timeline_page("Settings");
    assert(hmi_timeline_pop(&e) && !strcmp(e.page,"Settings"));
    return 0;
}

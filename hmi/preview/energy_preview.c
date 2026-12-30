/* Host preview: render the Energy Overview with the real view code and the
 * bench scenarios into raw BGRX frames (800 x 480), one file per scenario.
 * Not firmware; see hmi/preview/README.md. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"
#include "hmi_view_header.h"
#include "sdkconfig.h"
#include "hmi_page_scope.h"
#include "energy_events.h"
#include "energy_overview.h"
#include "energy_bench_scenarios.h"

enum { W = 800, H = 480 };
static uint8_t frame[W * H * 4];
static uint8_t previous[W * H * 4];

/* Collaborators of the bench view that are not part of the preview. */
void product_ui_note_input(void) {}
void energy_live_next_case(void) {}
void energy_live_refresh(void) {}

/* What each refresh actually redraws: pixels flushed, and whether any flushed
 * area touched the chart plot. */
static uint32_t flushed_px,flush_count;
static bool flushed_plot;
static void flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels)
{
    (void)pixels;
    flush_count++;
    flushed_px+=lv_area_get_size(area);
    if(area->x1<=780&&area->x2>=52&&area->y1<=428&&area->y2>=346)flushed_plot=true;
    lv_display_flush_ready(display);
}
static void reset_flushed(void){flushed_px=0;flush_count=0;flushed_plot=false;}

/* The offline view must actually draw all three mandatory nodes, not just
 * a blank card. Sample rendered pixels rather than the input view model. */
static unsigned color_count(int x1,int y1,int x2,int y2,uint32_t rgb)
{
    unsigned count=0;
    for(int y=y1;y<y2;y++)for(int x=x1;x<x2;x++){
        const uint8_t *p=&frame[(y*W+x)*4];
        if(p[0]==(uint8_t)rgb&&p[1]==(uint8_t)(rgb>>8)&&p[2]==(uint8_t)(rgb>>16))count++;
    }
    return count;
}
static bool offline_frame(const char *prefix,lv_display_t *display,lv_obj_t *view,const char *name)
{
    const energy_display_data_t empty={0};
    energy_overview_render(&empty);
    lv_obj_invalidate(view);
    lv_tick_inc(100);
    lv_refr_now(display);
    if(color_count(0,H-1,W,H,0x202B37)!=W){
        fprintf(stderr,"Energy footer does not cover the last display row (%s)\n",name);
        return false;
    }
    if(color_count(24,60,82,125,0x8193A5)<20 ||
       color_count(24,130,82,197,0x8192A3)<20 ||
       color_count(24,208,82,279,0x8193A5)<20 ||
       color_count(277,113,387,225,0x202D3A)<1000 ||
       color_count(92,99,208,127,0xA9BCCB)<8 ||
       color_count(92,253,208,281,0xA9BCCB)<8 ||
       color_count(282,174,402,207,0xA9BCCB)<10 ||
       color_count(12,61,429,281,0xFF993E)>0 ||
       color_count(12,61,429,281,0x65D2A7)>0 ||
       color_count(12,61,429,281,0x49BDE9)>0){
        fprintf(stderr,"Offline flow nodes or muted values missing, or active colors present (%s)\n",name);
        return false;
    }
    char path[256];
    snprintf(path,sizeof path,"%s_%s.bgrx",prefix,name);
    FILE *f=fopen(path,"wb");
    if(!f){perror(path);return false;}
    const bool ok=fwrite(frame,1,sizeof frame,f)==sizeof frame;
    fclose(f);
    return ok;
}

static bool write_frame(const char *prefix,const char *name)
{
    char path[256];
    snprintf(path,sizeof path,"%s_%s.bgrx",prefix,name);
    FILE *f=fopen(path,"wb");
    if(!f){perror(path);return false;}
    const bool ok=fwrite(frame,1,sizeof frame,f)==sizeof frame;
    fclose(f);
    return ok;
}

static void redraw(lv_display_t *display,lv_obj_t *view,uint32_t ms)
{
    lv_obj_invalidate(view);
    lv_tick_inc(ms);
    /* The pulse phase follows the animation timer (#115), as on the device, not the tick at draw time. */
    (void)lv_timer_handler();
    lv_refr_now(display);
}

/* Rows outside the flow card (y 51..275) must not change between frames. */
static bool same_outside_flow(void)
{
    const size_t row=W*4;
    return !memcmp(frame,previous,51*row) &&
           !memcmp(frame+275*row,previous+275*row,(H-275)*row);
}

/* Pulses move on active links only: two frames 200 ms apart differ inside
 * the flow card and nowhere else; with valid zero power they are identical. */
static bool animation_frames(lv_display_t *display,lv_obj_t *view)
{
    energy_display_data_t d;
    energy_bench_scenario(0,&d);
    energy_overview_render(&d);
    redraw(display,view,100);
    memcpy(previous,frame,sizeof frame);
    redraw(display,view,200);
    if(!memcmp(frame,previous,sizeof frame)||!same_outside_flow()){
        fprintf(stderr,"Active flow: pulse did not move, or moved outside the flow card\n");
        return false;
    }
    const energy_display_reading_t zero={ENERGY_DISPLAY_VALID,0.0};
    d.pv=d.grid=d.house=d.battery=zero;
    energy_overview_render(&d);
    redraw(display,view,100);
    memcpy(previous,frame,sizeof frame);
    redraw(display,view,200);
    if(memcmp(frame,previous,sizeof frame)||color_count(92,99,208,127,0xFF993E)<10){
        fprintf(stderr,"Valid zero power must not animate\n");
        return false;
    }
    return true;
}

/* Redraw the whole view at the same tick: the frame must not change, so a
 * partial update never leaves stale pixels. */
static bool matches_full_redraw(lv_display_t *display,lv_obj_t *view,const char *what)
{
    memcpy(previous,frame,sizeof frame);
    lv_obj_invalidate(view);
    lv_refr_now(display);
    if(memcmp(frame,previous,sizeof frame)){
        fprintf(stderr,"Partial redraw differs from a full redraw (%s)\n",what);
        return false;
    }
    return true;
}

static bool axis_label(lv_obj_t *obj,const char *s)
{
    if(lv_obj_has_flag(obj,LV_OBJ_FLAG_HIDDEN))return false;
    if(lv_obj_check_type(obj,&lv_label_class) && !strcmp(lv_label_get_text(obj),s)){
        lv_area_t box;
        lv_obj_get_coords(obj,&box);
        if(box.x2<60 && box.y1>330 && box.y2<442)return true;
    }
    for(uint32_t i=0;i<lv_obj_get_child_count(obj);i++)
        if(axis_label(lv_obj_get_child(obj,i),s))return true;
    return false;
}

/* Y ticks stay in place, including the zero beneath the violet pointer. */
static bool average_flag_frames(lv_display_t *display,lv_obj_t *view)
{
    energy_display_hour_t points[ENERGY_CHART_POINTS]={0};
    energy_display_data_t d={.history=points,.history_count=ENERGY_CHART_POINTS};
    const int watts[]={500,510,1000,0,500};
    const char *labels[]={"0.50","0.51","1.00","0.00","0.50"};
    for(size_t i=0;i<sizeof watts/sizeof watts[0];i++){
        points[ENERGY_CHART_POINTS-1].house=(energy_display_reading_t){ENERGY_DISPLAY_VALID,watts[i]};
        energy_overview_render(&d);
        lv_refr_now(display);
        const int cy=346+(int)lround((2000-watts[i])*82.0/3000);
        if(!axis_label(view,"0") || !axis_label(view,"1") || !axis_label(view,labels[i]) ||
           color_count(50,cy-8,59,cy+9,0x713105)!=81 ||
           color_count(60,cy,780,cy+2,0xFFAB45)<700 ||
           !matches_full_redraw(display,view,"floating average"))return false;
    }
    d.history_count=0;
    energy_overview_render(&d);
    lv_refr_now(display);
    return axis_label(view,"0") && !color_count(12,338,59,438,0x713105) &&
           matches_full_redraw(display,view,"average hidden");
}

/* Moving the mean and clipping through a band must preserve its fill. */
static bool average_band_frames(lv_display_t *display,lv_obj_t *view)
{
    energy_display_hour_t points[ENERGY_CHART_POINTS]={0};
    points[0].house=(energy_display_reading_t){ENERGY_DISPLAY_VALID,0};
    points[ENERGY_CHART_POINTS-1].house=(energy_display_reading_t){ENERGY_DISPLAY_VALID,1600};
    const energy_events_t events={.rows={{30000,47700,1,ENERGY_DISPLAY_STALE,1}},.count=1};
    const energy_display_data_t d={.history=points,.history_count=ENERGY_CHART_POINTS,
        .history_span=ENERGY_SPAN_24H,.event_now=86400,.events=&events};
    energy_overview_render(&d);
    lv_obj_invalidate(view);
    lv_refr_now(display);
    if(color_count(318,347,448,427,0x7E2937)<8500||
       color_count(308,346,313,428,0xFF5858)!=0||
       color_count(455,346,461,428,0x56E295)!=0)return false;

    /* With the 1 kW step, 800 W to 830 W moves the mean from y=379 to 378. */
    reset_flushed();
    points[ENERGY_CHART_POINTS-1].house.watts=1660;
    energy_overview_render(&d);
    lv_refr_now(display);
    if(!flushed_plot||flushed_px>=W*H)return false;
    if(!matches_full_redraw(display,view,"average crosses outage bands"))return false;

    const lv_area_t stripe={.x1=280,.y1=369,.x2=480,.y2=372};
    const lv_area_t overlap={.x1=284,.y1=370,.x2=484,.y2=376};
    lv_obj_invalidate_area(view,&stripe);
    lv_obj_invalidate_area(view,&overlap);
    lv_refr_now(display);
    return matches_full_redraw(display,view,"clipped outage bands");
}

/* A quality transition can hide a point without changing the historical
 * averages. Check both ends of the time axis and both plot limits. */
static bool event_edge_frames(lv_display_t *display,lv_obj_t *view)
{
    energy_display_hour_t points[ENERGY_CHART_POINTS]={0};
    points[0].house=(energy_display_reading_t){ENERGY_DISPLAY_VALID,2000};
    points[ENERGY_CHART_POINTS-1].house=(energy_display_reading_t){ENERGY_DISPLAY_VALID,-1000};
    const energy_events_t events={.rows={
        {60,90,1,ENERGY_DISPLAY_STALE,1},
        {3650,0,1,ENERGY_DISPLAY_STALE,0}
    },.count=2};
    energy_display_data_t d={.history=points,.history_count=ENERGY_CHART_POINTS,
        .history_span=ENERGY_SPAN_1H,.event_now=3660};
    energy_overview_render(&d);
    redraw(display,view,100);
    if(!color_count(57,343,64,350,0x65D2A7)||!color_count(777,425,784,432,0x65D2A7)){
        fprintf(stderr,"Isolated history points missing at plot edges\n");
        return false;
    }
    d.events=&events;
    energy_overview_render(&d);
    lv_refr_now(display);
    if(!matches_full_redraw(display,view,"mask edge points"))return false;
    if(color_count(57,343,64,350,0x65D2A7)||color_count(777,425,784,432,0x65D2A7)){
        fprintf(stderr,"Masked edge points still visible\n");
        return false;
    }
    d.events=NULL;
    energy_overview_render(&d);
    lv_refr_now(display);
    return matches_full_redraw(display,view,"restore edge points");
}

static bool within(const char *what,uint32_t px,uint32_t budget)
{
    printf("%s redraws %lu px (budget %lu)\n",what,(unsigned long)px,(unsigned long)budget);
    if(px&&px<=budget)return true;
    fprintf(stderr,"%s redraws %lu px (budget %lu)\n",what,(unsigned long)px,(unsigned long)budget);
    return false;
}

/* The device redraws only what changed (#96). Budgets in pixels; the flow card
 * alone is about 101 000, the screen 384 000. */
enum { PULSE_STEP_BUDGET=25000, VALUE_UPDATE_BUDGET=60000, HISTORY_STEP_BUDGET=12000 };
static bool incremental_frames(lv_display_t *display,lv_obj_t *view,bool battery,bool solar)
{
    energy_overview_configure_battery(battery);
    energy_overview_configure_solar(solar);
    energy_display_data_t d;
    energy_bench_scenario(0,&d);
    static energy_display_hour_t hours[ENERGY_CHART_POINTS];
    static energy_display_consumer_t consumers[16];
    if(d.history_count>ENERGY_CHART_POINTS||d.consumer_count>16)return false;
    memcpy(hours,d.history,d.history_count*sizeof *hours);
    memcpy(consumers,d.consumers,d.consumer_count*sizeof *consumers);
    d.history=hours;
    d.consumers=consumers;
    energy_overview_render(&d);
    redraw(display,view,100);
    bool ok=true;

    /* One animation step: only the pulse tracks. */
    reset_flushed();
    lv_tick_inc(100);
    lv_timer_handler();
    lv_refr_now(display);
    printf("Pulse flushes %lu (battery=%d solar=%d)\n",(unsigned long)flush_count,battery,solar);
    ok=within("Pulse step",flushed_px,PULSE_STEP_BUDGET)&&ok;
    ok=matches_full_redraw(display,view,"pulse step")&&ok;

    /* New readings with the same history: the chart plot stays untouched. */
    d.pv.watts*=1.1;
    d.house.watts*=1.05;
    d.grid.watts*=0.9;
    for(size_t i=0;i<d.consumer_count;i++)consumers[i].power.watts*=1.1;
    reset_flushed();
    energy_overview_render(&d);
    lv_refr_now(display);
    ok=within("Value update",flushed_px,VALUE_UPDATE_BUDGET)&&ok;
    if(flushed_plot){
        fprintf(stderr,"Value update redraws the chart plot\n");
        ok=false;
    }
    ok=matches_full_redraw(display,view,"value update")&&ok;

    /* The newest history point moves. Include the average key and changed reference rows. */
    hours[d.history_count-1].house.watts+=400;
    reset_flushed();
    energy_overview_render(&d);
    lv_refr_now(display);
    ok=within("History step",flushed_px,HISTORY_STEP_BUDGET)&&ok;
    ok=matches_full_redraw(display,view,"history step")&&ok;

    /* Nothing new: nothing to draw. */
    reset_flushed();
    energy_overview_render(&d);
    lv_refr_now(display);
    if(flushed_px){
        fprintf(stderr,"Unchanged data redraws %lu px\n",(unsigned long)flushed_px);
        ok=false;
    }
    energy_overview_configure_solar(true);
    return ok;
}

/* Solar not configured, Grid and House live: Solar stays muted with NOT SET
 * and never shows its accent colour, the configured links keep animating. */
static bool partial_frame(const char *prefix,lv_display_t *display,lv_obj_t *view)
{
    energy_overview_configure_power(false,true,true);
    energy_display_data_t d;
    energy_bench_scenario(1,&d);
    energy_overview_render(&d);
    redraw(display,view,100);
    const bool ok=color_count(20,60,210,126,0xFF993E)==0 &&
                  color_count(20,215,210,282,0x49BDE9)>100;
    energy_overview_configure_power(true,true,true);
    if(!ok){
        fprintf(stderr,"Partial binding: Solar not muted or Grid not shown\n");
        return false;
    }
    return write_frame(prefix,"partial");
}

/* An uninstalled battery keeps its grey housing. An installed battery
 * without telemetry has a distinct status and no charge indication. */
static bool battery_frames(const char *prefix,lv_display_t *display,lv_obj_t *view)
{
    energy_display_data_t d;
    energy_overview_configure_battery(false);
    energy_bench_scenario(0,&d);
    energy_overview_render(&d);
    redraw(display,view,100);
    if(color_count(24,130,82,197,0x8192A3)<20||color_count(92,176,208,201,0x8192A3)<10||color_count(12,61,429,281,0xA6A0FA)!=0){
        fprintf(stderr,"Missing disabled battery placeholder or live battery colour\n");
        return false;
    }
    if(!write_frame(prefix,"battery_off"))return false;
    energy_overview_configure_battery(true);
    energy_bench_scenario(1,&d);
    energy_overview_render(&d);
    redraw(display,view,100);
    const bool ok=color_count(24,130,82,197,0x8192A3)>20 && color_count(92,176,208,201,0xA9BCCB)>8 &&
                  color_count(12,61,429,281,0xA6A0FA)==0;
    energy_overview_configure_battery(false);
    if(!ok){
        fprintf(stderr,"Battery enabled without data: node missing or shown as live\n");
        return false;
    }
    return write_frame(prefix,"battery_missing");
}

/* Solar is offline, Grid invalid and House has no data (dashed track).
 * The two fault colours differ. Amber is reserved for delayed readings. */
static bool status_frame(const char *prefix,lv_display_t *display,lv_obj_t *view)
{
    energy_display_data_t d;
    energy_bench_scenario(3,&d);
    energy_overview_render(&d);
    redraw(display,view,100);
    const bool ok=color_count(20,60,210,126,0xFF5858)>100 &&
                  color_count(20,60,210,126,0xEDAA53)==0 &&
                  color_count(20,60,210,126,0xE5534B)==0 &&
                  color_count(20,215,210,282,0xE5534B)>100 &&
                  color_count(20,215,210,282,0xFF5858)==0 &&
                  color_count(20,215,210,282,0xEDAA53)==0 &&
                  color_count(260,98,404,240,0x6B7C8D)>100 &&
                  color_count(260,98,404,240,0xFF5858)==0 &&
                  color_count(260,98,404,240,0xEDAA53)==0 &&
                  color_count(260,98,404,240,0xE5534B)==0;
    if(!ok){
        fprintf(stderr,"Source status not visible: offline, invalid or no-data ring missing\n");
        return false;
    }
    return write_frame(prefix,"status");
}

/* Physical circle on the 7-inch panel. The framebuffer must be taller
 * than wide because 448 vertical design units occupy 480 hardware rows. */
static bool round_on_panel(int cx,int cy,int radius)
{
    int left=W,right=0,top=H,bottom=0;
    for(int y=cy-radius-9;y<=cy+radius+9;y++){
        for(int x=cx-radius-2;x<=cx+radius+2;x++){
            /* Exclude the horizontal link and its pulse markers. */
            if(abs(y-cy)<=8||color_count(x,y,x+1,y+1,0x151E28))continue;
            if(x<left)left=x;
            if(x>right)right=x;
            if(y<top)top=y;
            if(y>bottom)bottom=y;
        }
    }
    const int w=right-left+1,h=bottom-top+1;
    printf("Node at %d,%d occupies %d x %d pixels\n",cx,cy,w,h);
    return abs(w-2*radius)<=4 && abs(448*h-480*w)<=448*2;
}

static bool solar_frame(const char *prefix,lv_display_t *display,lv_obj_t *view)
{
    energy_display_data_t d;
    energy_overview_configure_solar(false);
    energy_bench_scenario(1,&d);
    d.grid.watts=d.house.watts;
    energy_overview_render(&d);
    redraw(display,view,100);
    if(!round_on_panel(342,169,82))return false;
    /* Fixed geometry, muted solar with no generation anywhere below the header. */
    const bool ok=color_count(0,45,W,H,0xFF993E)==0 &&
                  color_count(24,60,82,125,0x8193A5)>20 &&
                  color_count(92,99,208,127,0x8192A3)>10 &&
                  color_count(24,130,82,197,0x8192A3)>20 &&
                  color_count(90,240,201,252,0x49BDE9)>50 &&
                  color_count(214,159,234,179,0xD1DCE6)>5 &&
                  color_count(232,163,258,175,0x65D2A7)>10;
    energy_overview_configure_solar(true);
    if(!ok){
        fprintf(stderr,"Disabled sources changed the layout or retained live data\n");
        return false;
    }
    return write_frame(prefix,"solar_off");
}

/* Pulse density shows power against the grid connection limit: the same
 * 2.5 kW grid flow at a 2.5 kW limit fills the grid branch with pulses, at a
 * 50 kW limit it shows at most one. */
static unsigned link_pulses(lv_display_t *display,lv_obj_t *view,uint32_t limit_w)
{
    energy_display_data_t d;
    energy_overview_configure_grid_limit(limit_w);
    energy_bench_scenario(1,&d);
    energy_overview_render(&d);
    redraw(display,view,100);
    return color_count(89,237,226,255,0xFFFFFF);
}

static bool density_frames(const char *prefix,lv_display_t *display,lv_obj_t *view)
{
    energy_overview_configure_solar(false);
    const unsigned sparse=link_pulses(display,view,50000);
    const unsigned dense=link_pulses(display,view,2500);
    const bool ok=dense>150 && dense>4*sparse && write_frame(prefix,"density_max");
    energy_overview_configure_grid_limit(ENERGY_GRID_LIMIT_DEFAULT_W);
    energy_overview_configure_solar(true);
    if(!ok){
        fprintf(stderr,"Pulse density does not follow power (dense %u, sparse %u)\n",dense,sparse);
        return false;
    }
    return true;
}

/* Live chart just after boot: only the current slot has data. It must show
 * as a dot at "Now", not as an empty chart. */
static bool first_hour_frame(const char *prefix,lv_display_t *display,lv_obj_t *view)
{
    energy_display_hour_t points[ENERGY_CHART_POINTS];
    const energy_display_reading_t none={ENERGY_DISPLAY_MISSING,NAN};
    for(size_t i=0;i<ENERGY_CHART_POINTS;i++)
        points[i]=(energy_display_hour_t){none,none,none,{none,none,none}};
    points[ENERGY_CHART_POINTS-1].house=(energy_display_reading_t){ENERGY_DISPLAY_VALID,1000.0};
    energy_display_data_t d;
    energy_bench_scenario(1,&d);
    d.history=points;
    d.history_count=ENERGY_CHART_POINTS;
    d.history_span=ENERGY_SPAN_1H;
    energy_overview_render(&d);
    redraw(display,view,100);
    const bool ok=color_count(760,341,784,430,0x65D2A7)>15 && color_count(60,341,750,430,0x65D2A7)==0;
    if(!ok){
        fprintf(stderr,"First live slot not shown as a dot at Now\n");
        return false;
    }
    return write_frame(prefix,"history_first_hour");
}

static lv_point_t touch_point;
static bool pressed;
static void read_touch(lv_indev_t *device,lv_indev_data_t *data)
{
    (void)device;
    data->point=touch_point;
    data->state=pressed?LV_INDEV_STATE_PRESSED:LV_INDEV_STATE_RELEASED;
}

static void tap_at(lv_indev_t *device,int x,int y)
{
    touch_point=(lv_point_t){x,y};
    pressed=true;
    lv_indev_read(device);
    pressed=false;
    lv_indev_read(device);
}

static bool has_text(lv_obj_t *obj,const char *s)
{
    if(lv_obj_has_flag(obj,LV_OBJ_FLAG_HIDDEN))return false;
    if(lv_obj_check_type(obj,&lv_label_class) && !strcmp(lv_label_get_text(obj),s))return true;
    for(uint32_t i=0;i<lv_obj_get_child_count(obj);i++)
        if(has_text(lv_obj_get_child(obj,i),s))return true;
    return false;
}

static bool digit_frames(lv_display_t *display,lv_obj_t *view)
{
    energy_display_data_t d={.event_now=165,.simulated=true};
    d.pv=d.grid=d.house=(energy_display_reading_t){ENERGY_DISPLAY_VALID,1000};
    energy_overview_render(&d);
    for(int i=0;i<12;i++)redraw(display,view,100);
    d.event_now++;
    d.house.watts=3000;
    d.grid.watts=-4000;
    energy_overview_render(&d);
    if(!has_text(view,"1.00 kW") || !has_text(view,"Grid export") || !has_text(view,"4.00"))return false;
    redraw(display,view,100);
    redraw(display,view,100);
    if(!has_text(view,"2.00 kW"))return false;
    /* A late tick cancels the last half of the roll. */
    redraw(display,view,160);
    if(!has_text(view,"3.00 kW"))return false;
    d.event_now++;
    d.house.watts=5000;
    energy_overview_render(&d);
    if(!has_text(view,"5.00 kW"))return false;
    d.house.state=ENERGY_DISPLAY_STALE;
    energy_overview_render(&d);
    return has_text(view,"-- kW");
}

/* Exercise real legend targets, chart motion with idle flow links, the
 * changing scale and a rolling window. Always compare at the same tick. */
static bool curve_frames(const char *prefix,lv_display_t *display,lv_obj_t *view)
{
    energy_display_hour_t h[ENERGY_CHART_POINTS]={0};
    energy_display_data_t d={.history=h,.history_count=ENERGY_CHART_POINTS,
        .history_span=ENERGY_SPAN_1H,.event_now=147,.simulated=true};
    for(int i=0;i<ENERGY_CHART_POINTS;i++){
        const double solar=900+850*sin(i*.27),house=1000+550*cos(i*.49);
        h[i].pv=(energy_display_reading_t){ENERGY_DISPLAY_VALID,solar};
        h[i].house=(energy_display_reading_t){ENERGY_DISPLAY_VALID,house};
        h[i].grid=(energy_display_reading_t){ENERGY_DISPLAY_VALID,house-solar};
    }
    d.pv=d.grid=d.house=(energy_display_reading_t){ENERGY_DISPLAY_VALID,0};
    energy_overview_render(&d);
    redraw(display,view,500);
    lv_indev_t *pointer=lv_indev_create();
    lv_indev_set_type(pointer,LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(pointer,read_touch);
    const int taps[]={388,524,675};
    const uint32_t colors[]={0xFF993E,0x65D2A7,0x49BDE9};
    const char *names[]={"focus_solar","focus_house","focus_grid"};
    for(int k=0;k<3;k++){
        tap_at(pointer,taps[k],316);
        lv_refr_now(display);
        if(color_count(60,345,772,430,colors[k])<400 ||
           color_count(60,345,772,430,colors[(k+1)%3]) ||
           !matches_full_redraw(display,view,"legend focus") || !write_frame(prefix,names[k])){
            fprintf(stderr,"Legend did not focus series %d\n",k);
            return false;
        }
    }
    tap_at(pointer,taps[2],316);
    lv_refr_now(display);
    lv_indev_delete(pointer);
    for(int k=0;k<3;k++)if(color_count(60,345,772,430,colors[k])<300)return false;
    if(!matches_full_redraw(display,view,"clear focus"))return false;
    for(int change=0;change<3;change++){
        d.event_now++;
        if(change==2)memmove(h,h+1,(ENERGY_CHART_POINTS-1)*sizeof *h);
        h[47].grid.watts=change==0?1800:change==1?-2600:1500;
        energy_overview_render(&d);
        lv_refr_now(display);
        for(int i=0;i<4;i++){
            memcpy(previous,frame,sizeof frame);
            reset_flushed();
            lv_tick_inc(100);
            lv_timer_handler();
            lv_refr_now(display);
            if(!flushed_plot || !memcmp(previous+W*346*4,frame+W*346*4,82*W*4) ||
               (!change && flushed_px>HISTORY_STEP_BUDGET) ||
               !matches_full_redraw(display,view,"moving plot")){
                fprintf(stderr,"Missing or inconsistent motion at change %d tick %d\n",change,i);
                return false;
            }
        }
        reset_flushed();
        lv_tick_inc(100);
        lv_timer_handler();
        lv_refr_now(display);
        if(flushed_plot)return false;
    }
    /* Removing a binding also removes its cached history. */
    energy_overview_configure_power(true,false,true);
    energy_overview_render(&d);
    lv_refr_now(display);
    if(color_count(60,345,772,430,colors[2]) || !matches_full_redraw(display,view,"unbind Grid"))return false;
    energy_overview_configure_power(true,true,true);
    energy_overview_render(&d);
    lv_refr_now(display);
    return color_count(60,345,772,430,colors[2])>300;
}

/* Use the actual framebuffer for a recovered interruption and a second
 * interruption that is still open. Keep both sides of the gap visible. */
static bool chart_quality_frame(const char *prefix,lv_display_t *display,lv_obj_t *view)
{
    energy_display_hour_t points[ENERGY_CHART_POINTS]={0};
    for(size_t i=0;i<ENERGY_CHART_POINTS;i++){
        if((i>=17 && i<=25)||i>=44)continue;
        const double w=875+360*sin(i*.81)+150*cos(i*1.7);
        points[i].house=(energy_display_reading_t){ENERGY_DISPLAY_VALID,w};
    }
    static const energy_events_t events={.rows={
        {30000,47700,1,ENERGY_DISPLAY_STALE,1},
        {79000,0,1,ENERGY_DISPLAY_STALE,0}
    },.count=2};
    energy_display_data_t d={.history=points,.history_count=ENERGY_CHART_POINTS,
        .history_span=ENERGY_SPAN_24H,.event_now=86400,.events=&events,.simulated=true};
    energy_overview_render(&d);
    redraw(display,view,100);
    if(!write_frame(prefix,"chart_quality"))return false;
    if(color_count(310,346,312,428,0xFF5858)!=0 ||
       color_count(457,346,460,428,0x56E295)!=0 ||
       color_count(318,347,448,427,0x7E2937)<8500 ||
       color_count(750,347,778,427,0x7E2937)<1600 ||
       color_count(60,346,780,429,0xFFAB45)<220){
        fprintf(stderr,"Unexpected outage shading, edge colour or chart average\n");
        return false;
    }
    /* A tail-only change moves the reference across the entire chart. */
    d.events=NULL;
    energy_overview_render(&d);
    lv_refr_now(display);
    points[47].house=(energy_display_reading_t){ENERGY_DISPLAY_VALID,1999};
    energy_overview_render(&d);
    lv_refr_now(display);
    if(!matches_full_redraw(display,view,"average moves"))return false;
    d.history_count=0;
    energy_overview_render(&d);
    lv_refr_now(display);
    return !color_count(60,346,780,429,0xFFAB45) &&
           matches_full_redraw(display,view,"remove average");
}

/* Live 1 h time base: 48 points span the whole axis, one per 1.25 min. */
static bool hour_base_frame(const char *prefix,lv_display_t *display,lv_obj_t *view)
{
    energy_display_hour_t points[ENERGY_CHART_POINTS];
    const energy_display_reading_t none={ENERGY_DISPLAY_MISSING,NAN};
    for(size_t i=0;i<ENERGY_CHART_POINTS;i++){
        const double w=1500.0+1000.0*sin((double)i*0.4);
        points[i]=(energy_display_hour_t){none,{ENERGY_DISPLAY_VALID,w},none,{none,none,none}};
    }
    energy_display_data_t d;
    energy_bench_scenario(1,&d);
    d.history=points;
    d.history_count=ENERGY_CHART_POINTS;
    d.history_span=ENERGY_SPAN_1H;
    energy_overview_render(&d);
    redraw(display,view,100);
    bool ok=color_count(60,341,70,430,0x65D2A7)>0 && color_count(770,341,780,430,0x65D2A7)>0;
    for(int32_t x=60;x<780&&ok;x+=15)ok=color_count(x,341,x+15,430,0x65D2A7)>0;
    if(!ok){
        fprintf(stderr,"1 h time base does not span the chart\n");
        return false;
    }
    if(!write_frame(prefix,"history_1h"))return false;
    static const energy_events_t events={.rows={
        {600,1070,1,ENERGY_DISPLAY_STALE,1},
        {1700,1747,1,ENERGY_DISPLAY_STALE,1},
        {2500,3030,1,ENERGY_DISPLAY_INVALID,1}
    },.count=3};
    d.events=&events;
    d.event_now=3600;
    energy_overview_render(&d);
    redraw(display,view,100);
    if(!write_frame(prefix,"history_events"))return false;
    lv_indev_t *pointer=lv_indev_create();
    lv_indev_set_type(pointer,LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(pointer,read_touch);
    /* The popup overlaps the animated junction. Compare open and closed
     * views at the same phase so moving arrows cannot change the baseline. */
    const size_t before=color_count(220,140,570,285,0x1D2835);
    tap_at(pointer,392,360);
    redraw(display,view,0);
    ok=color_count(220,140,570,285,0x1D2835)>before+20000 &&
       write_frame(prefix,"history_detail");
    tap_at(pointer,300,270);
    redraw(display,view,0);
    lv_indev_delete(pointer);
    if(!ok||color_count(220,140,570,285,0x1D2835)!=before){
        fprintf(stderr,"Event detail did not open or restore the same frame on close\n");
        return false;
    }
    energy_events_t dense={0};
    for(unsigned i=0;i<24;i++){
        unsigned start=2200+i*55;
        energy_events_append(&dense,(energy_event_t){start,start+20,1,ENERGY_DISPLAY_STALE,1});
    }
    d.events=&dense;
    energy_overview_render(&d);
    redraw(display,view,0);
    return !color_count(498,346,778,428,0xFF5858) &&
           !color_count(498,346,778,428,0x56E295) &&
           color_count(498,346,778,428,0x7E2937)>6500 &&
           write_frame(prefix,"history_dense");
}

/* A subpixel outage at Now stays visible and touchable at 24 h. */
static bool short_band(lv_display_t *display,lv_obj_t *view)
{
    static const energy_events_t events={.rows={{3575,3600,1,ENERGY_DISPLAY_STALE,1}},.count=1};
    const energy_display_data_t d={.history_span=ENERGY_SPAN_24H,.event_now=3600,.events=&events};
    energy_overview_render(&d);
    redraw(display,view,0);
    if(color_count(778,346,780,428,0x7E2937)<140)return false;
    lv_indev_t *pointer=lv_indev_create();
    lv_indev_set_type(pointer,LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(pointer,read_touch);
    const unsigned before=color_count(220,140,570,285,0x1D2835);
    bool ok=true;
    const int targets[]={778,762};
    for(size_t i=0;i<2&&ok;i++){
        tap_at(pointer,targets[i],388);
        lv_refr_now(display);
        ok=color_count(220,140,570,285,0x1D2835)>before+20000;
        tap_at(pointer,300,270);
        lv_refr_now(display);
        ok=ok&&color_count(220,140,570,285,0x1D2835)==before;
    }
    lv_indev_delete(pointer);
    if(!ok)fprintf(stderr,"Short outage band did not open its detail\n");
    return ok;
}

/* kW: the card lists consumers largest first, whatever the input order,
 * and shows no phase rows. */
static bool consumers_kw_frame(const char *prefix,lv_display_t *display,lv_obj_t *view)
{
    static const energy_display_consumer_t smallest_first[]={
        {"Refrigerators",{ENERGY_DISPLAY_VALID,250}},{"Dishwasher",{ENERGY_DISPLAY_VALID,620}},
        {"Other",{ENERGY_DISPLAY_VALID,120}},{"Heat pump",{ENERGY_DISPLAY_VALID,1000}},
        {"Washing machine",{ENERGY_DISPLAY_VALID,500}}};
    energy_display_data_t d;
    energy_bench_scenario(1,&d);
    d.consumers=smallest_first;
    d.consumer_count=5;
    energy_overview_select_unit(false);
    energy_overview_render(&d);
    redraw(display,view,100);
    /* Row 1: Heat pump, first palette colour, the longest bar; row 2: Dishwasher. */
    const unsigned first=color_count(470,108,780,116,0x49BDE9),second=color_count(470,143,780,151,0xC295ED);
    const uint32_t phases[]={0xF08A5D,0xE77FB3,0xB8D86B};
    bool ok=first>300 && second>200 && first>second;
    for(size_t i=0;i<3;i++)ok=ok&&color_count(445,84,788,272,phases[i])==0;
    if(!ok){
        fprintf(stderr,"kW card: consumers not largest first (%u, %u) or phase rows shown\n",first,second);
        return false;
    }
    return write_frame(prefix,"consumers_kw");
}

/* A: the card and the chart switch to phase currents. The chart shows the
 * three phases and the dashed red fuse line, and no power series. */
static bool phases_amps_frame(const char *prefix,lv_display_t *display,lv_obj_t *view)
{
    energy_display_data_t d;
    energy_bench_scenario(2,&d);
    energy_overview_select_unit(true);
    energy_overview_render(&d);
    redraw(display,view,100);
    const uint32_t colors[]={0xF08A5D,0xE77FB3,0xB8D86B};
    bool ok=color_count(60,341,780,430,0xE5534B)>100 &&
            color_count(60,341,780,430,0x49BDE9)==0 && color_count(60,341,780,430,0x65D2A7)==0;
    for(size_t i=0;i<3;i++)ok=ok&&color_count(60,341,780,430,colors[i])>50&&
                              color_count(470,108,780,186,colors[i])>20;
    energy_overview_select_unit(false);
    if(!ok){
        fprintf(stderr,"A mode: phase series, fuse line or phase bars missing, or power drawn\n");
        return false;
    }
    return write_frame(prefix,"phases_amps");
}

/* Load against a 16 A fuse: L1 above the fuse is red, L2 above 80 % amber. */
static bool phases_over_frame(const char *prefix,lv_display_t *display,lv_obj_t *view)
{
    energy_display_data_t d;
    energy_bench_scenario(1,&d);
    d.phase_current[0]=(energy_display_reading_t){ENERGY_DISPLAY_VALID,18.9};
    d.phase_current[1]=(energy_display_reading_t){ENERGY_DISPLAY_VALID,13.5};
    d.phase_current[2]=(energy_display_reading_t){ENERGY_DISPLAY_VALID,4.0};
    energy_overview_configure_phase_fuse(16);
    energy_overview_select_unit(true);
    energy_overview_render(&d);
    redraw(display,view,100);
    const bool ok=color_count(470,108,780,118,0xE5534B)>100 &&
                  color_count(470,143,780,153,0xEDAA53)>100 &&
                  color_count(470,178,780,188,0xB8D86B)>20 &&
                  color_count(470,108,780,118,0xF08A5D)==0;
    const bool written=ok&&write_frame(prefix,"phases_over");
    energy_overview_select_unit(false);
    energy_overview_configure_phase_fuse(25);
    if(!ok){
        fprintf(stderr,"Phase load colours: over-fuse red or high amber missing\n");
        return false;
    }
    return written;
}

/* Replay mixed updates against a full redraw at the same tick (#118, #122).
 * Seeded for the same topology, disconnects and reversals on every CI run. */
static bool junction_frames(lv_display_t *display,lv_obj_t *view)
{
    energy_display_data_t d={0};
    energy_overview_configure_solar(true);
    energy_overview_configure_battery(false);
    d.grid=d.pv=(energy_display_reading_t){ENERGY_DISPLAY_VALID,5000};
    d.house=(energy_display_reading_t){ENERGY_DISPLAY_VALID,10000};
    energy_overview_render(&d);
    redraw(display,view,100);
    for(unsigned i=0;i<60;i++){
        if(i==12){
            d.pv.watts=0;
            d.grid.watts=d.house.watts=1390;
            energy_overview_render(&d);
        }
        lv_tick_inc(100);
        lv_timer_handler();
        lv_refr_now(display);
        if(!matches_full_redraw(display,view,"grid bend and junction"))return false;
    }
    return true;
}

static bool replay_damage(lv_display_t *display,lv_obj_t *view)
{
    uint32_t seed=1234567;
    for(unsigned i=0;i<120;i++){
        seed=1664525u*seed+1013904223u;
        energy_display_data_t d;
        energy_bench_scenario(0,&d);
        energy_overview_configure_solar((i/30)%2);
        energy_overview_configure_battery((i/60)%2);
        energy_overview_select_unit((i/15)%2);
        energy_overview_configure_phase_fuse((i/7)%2?16:25);
        d.grid.watts=(int32_t)(seed%6001)-3000;
        d.grid.state=i%9==0?ENERGY_DISPLAY_STALE:ENERGY_DISPLAY_VALID;
        d.battery_soc.value=seed%101;
        if(i%11==0)d.consumer_count=0;
        energy_overview_render(&d);
        lv_tick_inc(100);
        (void)lv_timer_handler();
        lv_refr_now(display);
        if(!matches_full_redraw(display,view,"mixed Energy transitions")){
            fprintf(stderr,"Transition %u failed\n",i);
            return false;
        }
    }
    return true;
}

/* Keep the artwork compact without shrinking the full-width tap targets. */
static bool check_header(lv_obj_t *view)
{
    for(int i=0;i<VIEW_COUNT;i++){
        int x=(W-80*VIEW_COUNT)/2+80*i;
        lv_point_t left={x,13},right={x+79,33};
        lv_obj_t *button=lv_indev_search_obj(view,&left);
        if(!button || button!=lv_indev_search_obj(view,&right) ||
           lv_obj_get_width(button)!=80 || lv_obj_get_height(button)!=HMI_VIEW_HEADER_HEIGHT)
            return false;
        lv_obj_t *icon=lv_obj_get_child_by_type(button,0,&lv_image_class);
        lv_obj_t *caption=lv_obj_get_child_by_type(button,0,&lv_label_class);
        if(!icon || !caption || lv_obj_get_width(icon)>24 || lv_obj_get_height(icon)<20 ||
           lv_obj_get_width(caption)>52 || lv_obj_get_height(caption)<11)
            return false;
    }
    return true;
}

static bool header_frames(const char *prefix,lv_display_t *display,hmi_view_header_connectivity_t *s)
{
    if(strcmp(lv_label_get_text(s->clock),"--:--") || !lv_obj_has_flag(s->mqtt,LV_OBJ_FLAG_HIDDEN))return false;
    /* UTC immediately either side of the Zagreb clock changes, plus midnight. */
    const struct { int64_t ms; const char *text; } cases[]={
        {1774745999999LL,"01:59"},{1774746000000LL,"03:00"},
        {1792889999999LL,"02:59"},{1792890000000LL,"02:00"},
        {1798585200000LL,"00:00"},{0,"--:--"},{1782902040000LL,"12:34"}
    };
    for(size_t i=0;i<sizeof cases/sizeof cases[0];i++){
        hmi_view_header_set_clock(s,cases[i].ms);
        if(strcmp(lv_label_get_text(s->clock),cases[i].text))return false;
    }
    hmi_view_header_set_connectivity(s,HMI_WIFI_STRONG,true);
    hmi_view_header_set_age(s,60);
    lv_refr_now(display);
    lv_area_t clock,age,mqtt;
    lv_obj_get_coords(s->clock,&clock);
    lv_obj_get_coords(s->age,&age);
    lv_obj_get_coords(s->mqtt,&mqtt);
    if(clock.x2>=160 || clock.x1<=mqtt.x2 || clock.x1<=age.x2 || age.y1<=mqtt.y2 ||
       !color_count(73,0,103,26,0x660066) || !write_frame(prefix,"header_last"))return false;
    hmi_view_header_set_connectivity(s,HMI_WIFI_OFFLINE,false);
    hmi_view_header_set_age(s,61);
    lv_refr_now(display);
    if(!lv_obj_has_flag(s->mqtt,LV_OBJ_FLAG_HIDDEN) || strcmp(lv_label_get_text(s->age),"OFFLINE") ||
       strcmp(lv_label_get_text(s->clock),"12:34") || !write_frame(prefix,"header_offline"))return false;
    hmi_view_header_set_connectivity(s,HMI_WIFI_STRONG,true);
    hmi_view_header_set_age(s,0);
    lv_refr_now(display);
    return lv_obj_has_flag(s->age,LV_OBJ_FLAG_HIDDEN) && !lv_obj_has_flag(s->mqtt,LV_OBJ_FLAG_HIDDEN);
}

int main(int argc, char **argv)
{
    const char *prefix = argc > 1 ? argv[1] : "energy";
    lv_init();
    lv_display_t *display = lv_display_create(W, H);
    lv_display_set_color_format(display, LV_COLOR_FORMAT_XRGB8888);
    lv_display_set_buffers(display, frame, NULL, sizeof frame, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(display, flush);

    /* Same composition as product_ui.c for the Energy page. */
    lv_obj_t *view = lv_obj_create(NULL);
    lv_obj_remove_style_all(view);
    lv_obj_set_style_bg_color(view, lv_color_hex(0x10171F), 0);
    lv_obj_set_style_bg_opa(view, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(view, LV_FLEX_FLOW_COLUMN);
    const char *const names[VIEW_COUNT] = {
#if CONFIG_HMI_ENABLE_WATER
        [WATER_PAGE] = "Water",
#endif
        [ENERGY_PAGE] = "Energy", [CABINET_PAGE] = "Cabinet", [DIAGNOSTICS_PAGE] = "Diagnostics",
    };
    const hmi_page_badge_t icons[VIEW_COUNT] = {
#if CONFIG_HMI_ENABLE_WATER
        [WATER_PAGE] = HMI_BADGE_WATER,
#endif
        [ENERGY_PAGE] = HMI_BADGE_ENERGY, [CABINET_PAGE] = HMI_BADGE_CABINET,
        [DIAGNOSTICS_PAGE] = HMI_BADGE_DIAGNOSTICS,
    };
    const uint32_t colors[VIEW_COUNT] = {
#if CONFIG_HMI_ENABLE_WATER
        [WATER_PAGE] = 0x49BDE9,
#endif
        [ENERGY_PAGE] = 0xEDC35B, [CABINET_PAGE] = 0xA6A0FA, [DIAGNOSTICS_PAGE] = 0xEDAA53,
    };
    hmi_view_header_connectivity_t status={0};
    const hmi_view_header_actions_t actions = {.connectivity=&status, .page_names = names, .page_icons = icons,
                                               .page_colors = colors};
    lv_obj_t *mode = hmi_view_header_create(view, "ENERGY OVERVIEW", ENERGY_PAGE, VIEW_COUNT, &actions);
    lv_label_set_text(mode, "MANUAL");
    energy_overview_configure_power(false,false,false);
    energy_overview_create(view);
    lv_screen_load(view);
    if(!offline_frame(prefix,display,view,"offline_boot"))return 1;
    if(!header_frames(prefix,display,&status)){
        fprintf(stderr,"Header clock, MQTT artwork or age warning failed\n");
        return 1;
    }
    if(!check_header(view)){
        fprintf(stderr,"Header artwork or tap target outside its bounds\n");
        return 1;
    }

    /* Resolve physical pointer coordinates through LVGL after layout. */
    lv_point_t kw={706,71},amps={754,71},flow={220,285},centre={220,170};
    lv_obj_t *kw_button=lv_indev_search_obj(view,&kw);
    lv_obj_t *amp_button=lv_indev_search_obj(view,&amps);
    lv_obj_t *flow_button=lv_indev_search_obj(view,&flow);
    if(!kw_button||!amp_button||kw_button==amp_button||
       !flow_button||flow_button==view||flow_button!=lv_indev_search_obj(view,&centre)){
        fprintf(stderr,"Energy touch targets do not match the native layout\n");
        return 1;
    }

    energy_overview_configure_power(true,true,true);
    for (unsigned i = 0; i < ENERGY_BENCH_SCENARIO_COUNT; i++) {
        energy_display_data_t d;
        energy_bench_scenario(i, &d);
        /* The design cases with a battery are shown with the setting on. */
        energy_overview_configure_battery(d.battery_installed);
        energy_overview_render(&d);
        lv_obj_invalidate(view);
        lv_tick_inc(100);
        lv_refr_now(display);
        if(i==0 && (!round_on_panel(342,169,82)||
            color_count(28,139,78,192,0xA6A0FA)<20||
            color_count(92,99,208,127,0xFF993E)<10))return 1;
        char path[256];
        snprintf(path, sizeof path, "%s_%u.bgrx", prefix, i);
        FILE *f = fopen(path, "wb");
        if (!f || fwrite(frame, 1, sizeof frame, f) != sizeof frame) {
            perror(path);
            return 1;
        }
        fclose(f);
    }
    energy_overview_configure_battery(true);
    if(!animation_frames(display,view))return 1;
    if(!incremental_frames(display,view,true,true)||!incremental_frames(display,view,false,true)||
       !incremental_frames(display,view,true,false)||!incremental_frames(display,view,false,false))return 1;
    energy_overview_configure_battery(true);
    energy_overview_configure_battery(false);
    if(!battery_frames(prefix,display,view))return 1;
    if(!solar_frame(prefix,display,view))return 1;
    if(!density_frames(prefix,display,view))return 1;
    if(!first_hour_frame(prefix,display,view))return 1;
    if(!chart_quality_frame(prefix,display,view))return 1;
    if(!hour_base_frame(prefix,display,view))return 1;
    if(!short_band(display,view))return 1;
    if(!event_edge_frames(display,view))return 1;
    if(!average_flag_frames(display,view)){
        fprintf(stderr,"AVG flag, axis labels or partial refresh failed\n");
        return 1;
    }
    if(!average_band_frames(display,view))return 1;
    if(!consumers_kw_frame(prefix,display,view))return 1;
    if(!phases_amps_frame(prefix,display,view))return 1;
    if(!phases_over_frame(prefix,display,view))return 1;
    if(!status_frame(prefix,display,view))return 1;
    if(!partial_frame(prefix,display,view))return 1;
    if(!offline_frame(prefix,display,view,"offline_recovery"))return 1;
    if(!junction_frames(display,view))return 1;
    if(!replay_damage(display,view))return 1;
    energy_overview_configure_solar(true);
    energy_overview_select_unit(false);
    if(!curve_frames(prefix,display,view))return 1;
    if(!digit_frames(display,view)){
        fprintf(stderr,"Unexpected power digit transition or late-frame fallback\n");
        return 1;
    }
    return 0;
}

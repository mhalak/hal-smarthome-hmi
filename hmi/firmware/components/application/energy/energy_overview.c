/* Energy Overview V3 (hmi/docs/design/energy_overview_v3.md).
 * Geometry follows the native 800 x 480 layout derived from the reference artwork in hmi/assets/design:
 * coordinates below are design (screen) pixels; the body starts under the
 * 43 px shared header. Presentation rules live in energy_overview_model.h.
 */
#include "energy_overview.h"
#include "energy_roboto.inc"
#include "energy_icons.inc"
#include "hmi_view_header.h"
#include "hmi_panel_geometry.h"
#include "energy_chart_motion.h"
#include <stdlib.h>
#include "energy_overview_model.h"
#include "energy_phase.h"
#include "energy_flow_phase.h"
#include "energy_damage.h"
#include "energy_cull.h"
#include "energy_draw_state.h"
#include "sdkconfig.h"
#if CONFIG_HMI_DIAG_LOG_INTERVAL_S > 0
#include "hmi_timeline.h"
#endif
#include "gui_perf.h"   /* after sdkconfig.h: the macros depend on CONFIG_HMI_UI_PERF_COUNTERS */
#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_attr.h"
#else
#define EXT_RAM_BSS_ATTR
#endif

#include "energy_live.h"
#include "product_ui.h"

enum {
    C_BG=0x10171F, C_HEADER=0x202B37, C_CARD=0x151E28, C_GREY=0x8192A3, C_RIM=0x344251,
    C_NODE=0x1D2835, C_RING_FILL=0x202D3A, C_RING_TRACK=0x374653,
    C_BAR=0x354150, C_JUNCTION=0xD1DCE6, C_TEXT=0xEEEEEE, C_WHITE=0xFFFFFF,
    C_CAPTION=0xDDDDDD, C_MUTED=0xA9BCCB, C_AXIS=0xB6C1CB, C_UNIT=0x9EAFBD,
    C_ZERO=0x536779, C_FOOTER=0xC2CCD5, C_WARN=0xEDAA53,
    C_PV=0xFF993E, C_HOUSE=0x65D2A7, C_GRID=0x49BDE9, C_BATTERY=0xA6A0FA,
    /* Source status: offline is red, invalid red, no data a dashed rim. */
    C_OFFLINE=0xFF5858, C_INVALID=0xE5534B, C_DASH=0x6B7C8D,
    C_INTERRUPTION=0x7E2937, C_AVERAGE=0xFFAB45, C_AVERAGE_BG=0x713105,
    /* Phases L1..L3; the fuse line is red like an exceeded limit. */
    C_L1=0xF08A5D, C_L2=0xE77FB3, C_L3=0xB8D86B, C_FUSE=0xE5534B
};
static const uint32_t phase_colors[ENERGY_PHASES]={C_L1,C_L2,C_L3};
enum { HOUSE_LABEL_W=120 };
enum {
    HEADER_H=HMI_VIEW_HEADER_HEIGHT, BODY_W=800, BODY_H=480-HEADER_H,
    CARD_TOP=51, CARD_H=240, ROWS=12, ROW_H=35,
    CHART_TOP=CARD_TOP+CARD_H+7, CHART_H=144, LEGEND_Y=CHART_TOP+19,
    FOOT_TOP=CHART_TOP+CHART_H+6, FOOT_H=480-FOOT_TOP, FOOT_TEXT=FOOT_TOP+21
};
/* Plot area for all time bases. */
enum { PLOT_L=60, PLOT_R=PLOT_L+EVENT_WIDTH, PLOT_T=CHART_TOP+48, PLOT_B=FOOT_TOP-20 };
enum { AVG_KEY_X=171, AVG_KEY_W=27, AVG_X=12, AVG_W=PLOT_L-AVG_X-1, AVG_HALF=8 };
enum { HISTORY_DOT_R=3 };
/* Top-right card: CONSUMERS in kW, PHASES in A. Phase rows: first row
 * top, row pitch and bar width. */
enum { PHASE_ROW_Y=86, PHASE_ROW_H=35, PHASE_BAR_W=303 };
/* kW | A toggle at the top right of the card. */
enum { TOGGLE_X=682, TOGGLE_Y=58, TOGGLE_W=96, TOGGLE_H=26 };
/* Ring gap between consumer segments, about 3 px on the circumference. */
#define RING_GAP_DEG 3.6

typedef energy_flow_point_t pt_t;
_Static_assert((int)ENERGY_DRAW_ROWS==(int)ROWS,"draw state rows must match the consumer rows");
static draw_state_t state;
static bool state_valid;
static bool bound_pv=true,bound_grid=true,bound_house=true;
static bool battery_enabled,solar_enabled=true;
static double grid_limit_w=ENERGY_GRID_LIMIT_DEFAULT_W;
static energy_unit_mode_t unit_mode=ENERGY_UNIT_KW;
static unsigned phase_fuse_a=ENERGY_FUSE_DEFAULT_A;

typedef struct { lv_obj_t *row,*dot,*name,*value,*track,*fill; } row_t;
static row_t rows[ROWS];
typedef struct { lv_obj_t *dot,*name,*value,*share,*track,*fill; } phase_row_t;
static phase_row_t phase_rows[ENERGY_PHASES];
static lv_obj_t *phase_panel,*phase_imbalance,*phase_fuse,*unit_knob,*unit_kw,*unit_a;
static lv_obj_t *card_title,*list,*no_consumers,*sim_label,*no_flow_data;
static lv_obj_t *pv_unit,*grid_unit,*bat_unit;
static lv_obj_t *pv_value,*pv_caption,*grid_value,*grid_caption;
static lv_obj_t *legend_pv,*legend_grid,*legend_house;
static lv_obj_t *bat_value,*bat_caption,*bat_soc;
static lv_obj_t *house_value,*house_state,*scale[4];
static lv_obj_t *chart_title,*axis[5],*chart_unit,*fuse_tag,*average_tag;
static lv_obj_t *average_flag,*average_value;
static lv_obj_t *foot_pv,*foot_house,*foot_high,*foot_low;

/* ---- drawing primitives (design coordinates) ---------------------------- */

static lv_area_t origin;   /* body coordinates; y shifted by the header */

/* True when the box meets the area being drawn; otherwise the primitive is skipped and counted (#117). */
static bool visible(const lv_layer_t *l,energy_box_t box)
{
    const lv_area_t *c=&l->_clip_area;
    const energy_box_t clip={c->x1,c->y1,c->x2,c->y2};
    if(energy_box_hits(&clip,box.x1,box.y1,box.x2,box.y2))return true;
    GUI_PERF_COUNT(GUI_PERF_CULLED);
    return false;
}

static void line(lv_layer_t *l,pt_t a,pt_t b,uint32_t color,int32_t width)
{
    if(!visible(l,energy_line_box(origin.x1+a.x,origin.y1+a.y,origin.x1+b.x,origin.y1+b.y,width)))return;
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color=lv_color_hex(color);
    d.width=width;
    d.opa=LV_OPA_COVER;
    d.round_start=1;
    d.round_end=1;
    d.p1.x=origin.x1+a.x; d.p1.y=origin.y1+a.y;
    d.p2.x=origin.x1+b.x; d.p2.y=origin.y1+b.y;
    lv_draw_line(l,&d);
}

static void polyline(lv_layer_t *l,const pt_t *p,size_t n,uint32_t color,int32_t width)
{
    for(size_t i=1;i<n;i++)line(l,p[i-1],p[i],color,width);
}

/* A travelling chevron fits the same damage box throughout the turn. */
static void arrow(lv_layer_t *l,pt_t p,int dx,int dy)
{
    if(!visible(l,energy_box_pad(origin.x1+p.x,origin.y1+p.y,origin.x1+p.x,origin.y1+p.y,PULSE_PAD)))return;
    const pt_t v[]={
        {p.x+energy_vector_pixel(-2*dx-4*dy),p.y+energy_vector_pixel(-2*dy+4*dx)},
        {p.x+energy_vector_pixel(2*dx),p.y+energy_vector_pixel(2*dy)},
        {p.x+energy_vector_pixel(-2*dx+4*dy),p.y+energy_vector_pixel(-2*dy-4*dx)}};
    polyline(l,v,3,0x122334,5);
    polyline(l,v,3,C_WHITE,3);
}

static void rect(lv_layer_t *l,int32_t x,int32_t y,int32_t w,int32_t h,int32_t radius,
                 uint32_t fill,lv_opa_t fill_opa,uint32_t border,int32_t border_w)
{
    const lv_area_t a={origin.x1+x,origin.y1+y,origin.x1+x+w-1,origin.y1+y+h-1};
    if(!visible(l,energy_rect_box(a.x1,a.y1,a.x2,a.y2,border_w)))return;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius=radius;
    d.bg_color=lv_color_hex(fill);
    d.bg_opa=fill_opa;
    d.border_color=lv_color_hex(border);
    d.border_width=border_w;
    d.border_opa=border_w?LV_OPA_COVER:LV_OPA_TRANSP;
    lv_draw_rect(l,&d,&a);
}

static void circle(lv_layer_t *l,pt_t c,int32_t r,uint32_t fill,uint32_t border,int32_t width)
{
    const int32_t h=r<=5?hmi_panel_height(2*r+1):2*r+1;
    rect(l,c.x-r,c.y-r,2*r+1,h,LV_RADIUS_CIRCLE,fill,LV_OPA_COVER,border,width);
}

static void arc(lv_layer_t *l,pt_t c,int32_t radius,int32_t width,
                int32_t from,int32_t to,uint32_t color);

/* Status accents are shared by the source labels and house ring. */
static uint32_t status_color(uint8_t status,uint32_t accent)
{
    switch(status){
    case ENERGY_SOURCE_ONLINE:return accent;
    case ENERGY_SOURCE_OFFLINE:return C_OFFLINE;
    case ENERGY_SOURCE_INVALID:return C_INVALID;
    default:return C_RIM;
    }
}

/* Caption text: red for offline/invalid, otherwise muted but legible. */
static uint32_t status_text_color(uint8_t status)
{
    return status==ENERGY_SOURCE_OFFLINE||status==ENERGY_SOURCE_INVALID?
           status_color(status,C_MUTED):C_MUTED;
}

/* Arc in degrees clockwise from 12 o'clock; `radius` is the outer edge. */
static void arc(lv_layer_t *l,pt_t c,int32_t radius,int32_t width,
                int32_t from,int32_t to,uint32_t color)
{
    if(!visible(l,energy_arc_box(origin.x1+c.x,origin.y1+c.y,radius)))return;
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.color=lv_color_hex(color);
    d.opa=LV_OPA_COVER;
    d.width=width;
    d.radius=(uint16_t)radius;
    d.center.x=origin.x1+c.x;
    d.center.y=origin.y1+c.y;
    d.start_angle=(from+270)%360;
    d.end_angle=to-from>=360?d.start_angle+360:(to+270)%360;
    lv_draw_arc(l,&d);
}

/* All four tracks run from the equipment to the same junction. An absent
 * source still has a muted path, but no reading or motion. */
enum { FLOW_TOP=92, FLOW_MID=169, FLOW_BOTTOM=246, HOUSE_RADIUS=82 };
static const pt_t PV_C={53,FLOW_TOP},GRID_C={53,FLOW_BOTTOM},BAT_C={53,FLOW_MID};
static const pt_t HOUSE_C={342,FLOW_MID},JUNCTION={221,FLOW_MID};
static const pt_t PV_PATH[]={{70,FLOW_TOP},{221,FLOW_TOP},{221,FLOW_MID}};
static const pt_t GRID_PATH[]={{76,FLOW_BOTTOM},{221,FLOW_BOTTOM},{221,FLOW_MID}};
static const pt_t BAT_PATH[]={{78,FLOW_MID},{221,FLOW_MID}};
static const pt_t LOAD_PATH[]={{261,FLOW_MID},{221,FLOW_MID}};
#define PATH(p,link) {p,sizeof p/sizeof *p,s->flows.link,s->spacing_##link,0}
typedef struct { const pt_t *p; size_t n; energy_flow_t flow; uint32_t spacing,shift; } path_t;

static uint32_t grid_shift(const draw_state_t *s)
{
    return energy_grid_shift(s->flows,s->spacing_pv,s->spacing_grid,s->spacing_house);
}

static size_t pulse_paths(const draw_state_t *s,path_t out[4])
{
    size_t n=0;
    if(s->spacing_pv)out[n++]=(path_t)PATH(PV_PATH,pv);
    if(s->spacing_grid){
        out[n]=(path_t)PATH(GRID_PATH,grid);
        out[n++].shift=grid_shift(s);
    }
    if(s->spacing_battery)out[n++]=(path_t)PATH(BAT_PATH,battery);
    if(s->spacing_house)out[n++]=(path_t)PATH(LOAD_PATH,house);
    return n;
}

static lv_obj_t *body;

bool energy_overview_on_screen(void)
{
    return body&&lv_obj_get_screen(body)==lv_screen_active();
}

/* Invalidate a design-coordinate rectangle (inclusive) of the body. */
static void invalidate_design(int32_t x1,int32_t y1,int32_t x2,int32_t y2)
{
    lv_area_t a;
    lv_obj_get_coords(body,&a);
    const int32_t ox=a.x1,oy=a.y1-HEADER_H;
    a=(lv_area_t){ox+x1,oy+y1,ox+x2,oy+y2};
    GUI_PERF_RECT(a.x1,a.y1,a.x2,a.y2);
    lv_obj_invalidate_area(body,&a);
}

/* A rounded turn reaches inside the two perpendicular damage strips. */
static void invalidate_track(const pt_t *points,size_t count,int pad)
{
    for(size_t i=1;i<count;i++){
        const pt_t a=points[i-1],b=points[i];
        const energy_box_t box=energy_box_pad(a.x,a.y,b.x,b.y,pad);
        invalidate_design(box.x1,box.y1,box.x2,box.y2);
    }
    if(count==3){
        const pt_t corner=points[1];
        const int inward=corner.y<FLOW_MID?ENERGY_BEND_RADIUS:-ENERGY_BEND_RADIUS;
        const energy_box_t box=energy_box_pad(corner.x-ENERGY_BEND_RADIUS,corner.y+inward,
                                               corner.x,corner.y,pad);
        invalidate_design(box.x1,box.y1,box.x2,box.y2);
    }
}

static void invalidate_pulses(const draw_state_t *s)
{
    path_t paths[4];
    const size_t count=pulse_paths(s,paths);
    for(size_t i=0;i<count;i++)invalidate_track(paths[i].p,paths[i].n,PULSE_PAD);
}

/* Half-open distances hand off at the junction without painting twice. */
static void pulse(lv_layer_t *l,path_t path,uint32_t phase)
{
    const uint32_t total=energy_cable_length(path.p,path.n);
    const uint32_t first=energy_cable_first(total,path.flow,path.spacing,phase+path.shift);
    for(uint32_t d=first;d<total;d+=path.spacing){
        const energy_chevron_t c=energy_cable_at(path.p,path.n,path.flow,d);
        if(c.p.x<94||c.p.x>254)continue;
        arrow(l,c.p,c.dx,c.dy);
    }
}

static bool flow_active(energy_flows_t f)
{
    return f.pv||f.grid||f.house||f.battery;
}

/* Advanced once per animation update; every clip and pulse of the update draws this snapshot (#115). */
static energy_flow_phase_t flow_phase;

/* LVGL retains all submitted rectangles through refresh. A second tick before
 * paint uses whole tracks so queued rectangles cannot grow with every tick. */
static uint32_t painted_phase;
static bool pulse_pending,tracks_pending,flow_drawn;
static lv_timer_t *animation_timer;
static energy_frame_budget_t budget;
static void chart_tick(uint32_t now);
static void digit_tick(uint32_t now);

void energy_overview_animate(bool enable)
{
    if(!animation_timer)return;
    if(enable){
        lv_timer_resume(animation_timer);
    }else{
        lv_timer_pause(animation_timer);
        budget=(energy_frame_budget_t){0};
        pulse_pending=tracks_pending=flow_drawn=false;
        flow_phase.started=false;
    }
}

static void finish_refresh(lv_event_t *event)
{
    (void)event;
    if(flow_drawn){
        painted_phase=flow_phase.phase;
        pulse_pending=tracks_pending=false;
        flow_drawn=false;
    }
}

static bool invalidate_dots(uint32_t next)
{
    if(pulse_pending)return false;
    energy_damage_t damage={0};
    path_t paths[4];
    const size_t count=pulse_paths(&state,paths);
    uint32_t area=0;
    for(size_t i=0;i<count;i++){
        const path_t a=paths[i];
        area+=(2*PULSE_PAD+1)*energy_flow_path_length(a.p,a.n);
        if(!energy_damage_add(&damage,a.p,a.n,a.flow,a.spacing,painted_phase+a.shift)||
           !energy_damage_add(&damage,a.p,a.n,a.flow,a.spacing,next+a.shift))return false;
    }
    if(!energy_damage_worthwhile(&damage,area))return false;
    for(size_t i=0;i<damage.count;i++){
        const energy_box_t b=damage.box[i];
        invalidate_design(b.x1,b.y1,b.x2,b.y2);
    }
    return true;
}

static void animate_flow(lv_timer_t *timer)
{
    (void)timer;
    GUI_PERF_COUNT(GUI_PERF_ANIM_CALLBACKS);
    if(!energy_overview_on_screen())return;
    const uint32_t now=lv_tick_get();
    energy_frame_tick(&budget,now,CONFIG_HMI_ENERGY_ANIMATION_PERIOD_MS);
    chart_tick(now);
    digit_tick(now);
    if(!flow_active(state.flows))return;
    const uint32_t before=flow_phase.phase;
    const uint32_t next=energy_flow_phase_advance(&flow_phase,now);
    if(next==before||tracks_pending)return;
    if(!invalidate_dots(next)){
        invalidate_pulses(&state);
        tracks_pending=true;
    }
    pulse_pending=true;
}

/* Correct one node, including its icon and every ring segment, around its
 * own centre. Narrow pulse damage needs only the intersecting columns.
 * No page, label, plot or touch coordinate is transformed here. */
static void draw_node(lv_layer_t *parent,pt_t c,int32_t radius,
                      void (*paint)(lv_layer_t *,pt_t))
{
    const int32_t x=origin.x1+c.x,y=origin.y1+c.y,r=radius+2;
    const int32_t ry=hmi_panel_height(r)+1;
    if(!visible(parent,(energy_box_t){x-r,y-ry,x+r,y+ry}))return;
    lv_area_t area={x-r,y-r,x+r,y+r};
    /* Preserve edge coverage across the clip boundary. */
    if(area.x1<parent->_clip_area.x1-3)area.x1=parent->_clip_area.x1-3;
    if(area.x2>parent->_clip_area.x2+3)area.x2=parent->_clip_area.x2+3;
    lv_layer_t *node=lv_draw_layer_create(parent,LV_COLOR_FORMAT_ARGB8888,&area);
    if(!node){
        paint(parent,c);
        return;
    }
    paint(node,c);
    lv_draw_image_dsc_t d;
    lv_draw_image_dsc_init(&d);
    d.src=node;
    d.pivot.y=r;
    d.scale_y=HMI_ASPECT_Y;
    /* The primitives already have antialiased edges. Resampling them with
     * interpolation can round differently at partial redraw boundaries. */
    d.antialias=0;
    lv_draw_layer(parent,&d,&area);
}

static void artwork(lv_layer_t *l,pt_t c,const lv_image_dsc_t *art)
{
    const int32_t w=art->header.w,h=art->header.h;
    const int32_t x=origin.x1+c.x-w/2,y=origin.y1+c.y-h/2;
    if(!visible(l,(energy_box_t){x,y,x+w-1,y+h-1}))return;
    const lv_area_t a={x,y,x+w-1,y+h-1};
    lv_draw_image_dsc_t d;
    lv_draw_image_dsc_init(&d);
    d.src=art;
    lv_draw_image(l,&d,&a);
}

static void battery_icon(lv_layer_t *l)
{
    const bool live=state.valid_battery||state.soc>=0;
    const uint32_t face=live?C_BATTERY:C_GREY,edge=live?0xE3DBFF:0xA2B2C1;
    const uint32_t side=live?0x7364B6:0x506273;
    rect(l,44,133,18,8,2,side,LV_OPA_COVER,0,0);
    rect(l,45,133,16,3,1,edge,LV_OPA_COVER,0,0);
    rect(l,28,139,50,53,6,side,LV_OPA_COVER,0,0);
    rect(l,28,138,48,51,6,face,LV_OPA_COVER,0,0);
    rect(l,31,141,42,45,4,C_NODE,LV_OPA_COVER,0,0);
    rect(l,32,139,38,2,1,edge,LV_OPA_COVER,0,0);
    if(state.soc>0){
        const int h=(43*state.soc+99)/100;
        rect(l,33,185-h,38,h,2,0x443B70,LV_OPA_COVER,0,0);
        rect(l,33,185-h,38,h>1?2:1,0,side,LV_OPA_COVER,0,0);
    }
}

static void paint_house(lv_layer_t *l,pt_t house)
{
    const int32_t ring=HOUSE_RADIUS-5;
    /* House: filled disc, neutral track, then consumer segments. */
    circle(l,house,ring,C_RING_FILL,C_RING_FILL,0);
    /* The consumer ring track carries the house source status. */
    if(state.status_house==ENERGY_SOURCE_NO_DATA)
        for(int32_t a=0;a<360;a+=20)arc(l,house,ring+5,9,a,a+11,C_DASH);
    else arc(l,house,ring+5,9,0,360,state.status_house==ENERGY_SOURCE_ONLINE||
             state.status_house==ENERGY_SOURCE_NOT_SET?C_RING_TRACK:
             status_color(state.status_house,C_RING_TRACK));
    for(size_t i=0;i<state.segments;i++)
        arc(l,house,ring+5,9,state.segment[i].a,state.segment[i].b,state.segment[i].color);
    artwork(l,(pt_t){house.x,house.y-28},state.valid_house?&home_art:&home_muted);
}

/* Draw one continuous band, including a 14 px quarter turn for PV/grid. */
static void band(lv_layer_t *l,pt_t start,int offset,int width,uint32_t color)
{
    const int x=JUNCTION.x-offset,y=start.y-offset;
    if(start.y==FLOW_MID){
        line(l,(pt_t){start.x,y},(pt_t){JUNCTION.x,y},color,width);
        return;
    }
    const bool top=start.y<FLOW_MID;
    const int cx=JUNCTION.x-ENERGY_BEND_RADIUS-offset,cy=y+(top?ENERGY_BEND_RADIUS:-ENERGY_BEND_RADIUS);
    line(l,(pt_t){start.x,y},(pt_t){cx,y},color,width);
    arc(l,(pt_t){cx,cy},ENERGY_BEND_RADIUS+width/2,width,top?0:90,top?90:180,color);
    line(l,(pt_t){x,cy},(pt_t){x,FLOW_MID},color,width);
}

static void cable(lv_layer_t *l,pt_t start,energy_flow_t flow,uint32_t face,
                  uint32_t edge,uint32_t shade)
{
    if(!flow){face=0x657687;edge=0x91A2B1;shade=0x334251;}
    band(l,start,0,10,shade);
    band(l,start,1,6,face);
    band(l,start,3,2,edge);
    if(start.x<JUNCTION.x){
        rect(l,81,start.y-8,7,16,2,shade,LV_OPA_COVER,0,0);
        rect(l,82,start.y-7,4,13,1,face,LV_OPA_COVER,0,0);
        rect(l,82,start.y-6,4,3,1,edge,LV_OPA_COVER,0,0);
    }
}

static void draw_flow(lv_layer_t *l)
{
    const energy_flows_t f=state.flows;
    const uint32_t phase=flow_phase.phase;
    flow_drawn=true;
    GUI_PERF_PHASE(phase);
    cable(l,PV_PATH[0],f.pv,C_PV,0xFFD19D,0x694621);
    cable(l,GRID_PATH[0],f.grid,C_GRID,0xB7EDFF,0x24506C);
    cable(l,BAT_PATH[0],f.battery,C_BATTERY,0xE3DBFF,0x443B70);
    cable(l,LOAD_PATH[0],f.house,C_HOUSE,0xB6F9DC,0x1B5148);
    circle(l,JUNCTION,9,C_NODE,flow_active(f)?C_JUNCTION:C_GREY,3);
    circle(l,JUNCTION,3,flow_active(f)?C_HOUSE:C_GREY,0,0);
    path_t paths[4];
    const size_t count=pulse_paths(&state,paths);
    for(size_t i=0;i<count;i++)pulse(l,paths[i],phase);
    if(state.solar&&(state.status_pv==ENERGY_SOURCE_OFFLINE||state.status_pv==ENERGY_SOURCE_INVALID))
        rect(l,85,FLOW_TOP+12,3,17,1,status_text_color(state.status_pv),LV_OPA_COVER,0,0);
    if(state.battery&&(state.status_battery==ENERGY_SOURCE_OFFLINE||state.status_battery==ENERGY_SOURCE_INVALID))
        rect(l,85,FLOW_MID+12,3,17,1,status_text_color(state.status_battery),LV_OPA_COVER,0,0);
    if(state.status_grid==ENERGY_SOURCE_OFFLINE||state.status_grid==ENERGY_SOURCE_INVALID)
        rect(l,85,FLOW_BOTTOM+12,3,17,1,status_text_color(state.status_grid),LV_OPA_COVER,0,0);
    artwork(l,PV_C,state.valid_pv?&panel_art:&panel_muted);
    artwork(l,GRID_C,state.valid_grid?&pylon_art:&pylon_muted);
    battery_icon(l);
    draw_node(l,HOUSE_C,HOUSE_RADIUS,paint_house);
}

/* ---- history chart ---------------------------------------------------------- */

/* Series 0..2: PV, house and grid power; 3..5: phase L1..L3 current. */
static energy_display_reading_t series_value(const energy_display_hour_t *h,size_t which)
{
    if(!h)return (energy_display_reading_t){ENERGY_DISPLAY_MISSING,NAN};
    switch(which){
    case 0:return h->pv;
    case 1:return h->house;
    case 2:return h->grid;
    default:return h->phase[(which-3)%ENERGY_PHASES];
    }
}

static int average_row;
static EXT_RAM_BSS_ATTR energy_overlay_t overlay;
static EXT_RAM_BSS_ATTR energy_events_t displayed,details;
static uint32_t chart_now,chart_span;
static unsigned chart_sources;
static bool chart_utc;
static lv_obj_t *popup,*info;
static size_t detail_index;
static uint32_t detail_now;
static bool detail_utc;

/* Paint the background first so other healthy series retain their colours. */
static void draw_interruptions(lv_layer_t *l)
{
    for(int x=0;x<=EVENT_WIDTH;){
        int end=x+1;
        while(end<=EVENT_WIDTH&&overlay.shade[end]==overlay.shade[x])end++;
        if(overlay.shade[x])rect(l,PLOT_L+x,PLOT_T,end-x,PLOT_B-PLOT_T,0,
                                 C_INTERRUPTION,LV_OPA_COVER,0,0);
        x=end;
    }
}

/* A single opaque foreground object covers only the pixels inside its outline.
 * The ticks below it remain visible and are restored by LVGL when it moves. */
static void draw_average_flag(lv_event_t *e)
{
    lv_area_t box;
    lv_obj_get_coords(average_flag,&box);
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color=lv_color_hex(C_AVERAGE_BG);
    d.bg_opa=LV_OPA_COVER;
    lv_layer_t *layer=lv_event_get_layer(e);
    for(int k=-AVG_HALF;k<=AVG_HALF;k++){
        const int y=box.y1+AVG_HALF+k;
        const lv_area_t span={box.x1,y,box.x2-abs(k),y};
        lv_draw_rect(layer,&d,&span);
    }
}

/* Anchor the dash pattern to the plot, including on partial refreshes. */
static void draw_average(lv_layer_t *l)
{
    if(!average_row)return;
    for(int x=AVG_KEY_X;x<AVG_KEY_X+AVG_KEY_W;x+=10)
        rect(l,x,LEGEND_Y,7,2,0,C_AVERAGE,LV_OPA_COVER,0,0);
    if(origin.y1+average_row+1<l->_clip_area.y1||origin.y1+average_row>l->_clip_area.y2)return;
    for(int x=PLOT_L;x<PLOT_R;x+=12)
        rect(l,x,average_row,7,2,0,C_AVERAGE,LV_OPA_COVER,0,0);
}

/* Cache only the transparent traces in external RAM. One LVGL image per
 * clip instead of one draw task per pixel. Grid, outage bands, average and
 * touch coordinates stay in the original coordinate system. */
enum { PLOT_H=PLOT_B-PLOT_T, PLOT_PAD=2, TRACE_W=EVENT_WIDTH+1, TRACE_H=PLOT_H+1+2*PLOT_PAD };
typedef struct {
    float row[3][TRACE_W];
    float step,average;
} chart_frame_t;
static EXT_RAM_BSS_ATTR chart_frame_t start_frame,end_frame,frame;
static EXT_RAM_BSS_ATTR uint32_t pixels[TRACE_H][TRACE_W];
static const lv_image_dsc_t traces={
    .header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_ARGB8888,
             .w=TRACE_W,.h=TRACE_H,.stride=TRACE_W*4},
    .data_size=sizeof pixels,.data=(const uint8_t *)pixels
};
static const uint32_t power_colors[]={C_PV,C_HOUSE,C_GRID};
static const int legend_x[]={345,479,628};
static int focus=-1;
static bool chart_moving;
static uint32_t chart_start;
static int chart_first;
static float scroll_px;

static uint32_t trace_color(int k)
{
    const uint32_t rgb=unit_mode==ENERGY_UNIT_A?phase_colors[k]:power_colors[k];
    if(focus<0 || k==focus)return rgb;
    /* Muted traces remain identifiable even where they cross the gradient. */
    return ((rgb&0xfcfcfc)>>2)+((C_CARD&0xfcfcfc)>>2)*3;
}

static void paint_trace(int k,int first)
{
    const float *row=frame.row[k];
    const int source=unit_mode==ENERGY_UNIT_A?k+3:k;
    const uint32_t color=trace_color(k);
    const float radius=focus==k?1.45f:focus<0?1.05f:.85f;
    const int zero=unit_mode==ENERGY_UNIT_A?PLOT_H:2*PLOT_H/3;
    for(int x=first;x<TRACE_W;x++){
        const float y=row[x];
        if(y<0 || (overlay.mask[x]&(1u<<source)))continue;
        const float a=x>0 && row[x-1]>=0?row[x-1]:y;
        const float b=x<EVENT_WIDTH && row[x+1]>=0?row[x+1]:y;
        /* Cover the stroke between adjacent columns even on a steep flank.
         * Feather the two edge pixels using their fractional coverage. */
        const float low=y-radius-.5f+.75f*(fminf(y,fminf(a,b))-y);
        const float high=y+radius+.5f+.75f*(fmaxf(y,fmaxf(a,b))-y);
        const int from=(int)ceilf(low),to=(int)high;
        if(focus==k && !overlay.shade[x]){
            /* Fade to the zero line. Export shades upwards, not to the
             * bottom of the card. Do not cover the other two traces. */
            const int sign=y<zero?1:-1;
            const int edge=sign>0?to+1:from-1;
            const int distance=(zero-edge)*sign;
            if(distance>0){
                const int strength=(72<<8)/(distance+8);
                for(int j=0;j<distance;j++){
                    uint32_t *p=&pixels[PLOT_PAD+edge+j*sign][x];
                    if(!*p)*p=color|((uint32_t)((distance-j)*strength>>8)<<24);
                }
            }
        }
        for(int j=from;j<=to;j++){
            const float coverage=fminf(j-low,high-j);
            const uint32_t opacity=coverage>=1?255:(uint32_t)(coverage*255);
            if(opacity)pixels[PLOT_PAD+j][x]=color|(opacity<<24);
        }
    }
}

static void paint_traces(int first)
{
#if CONFIG_HMI_DIAG_LOG_INTERVAL_S > 0
    const uint64_t start=hmi_timeline_begin();
#endif
    for(int y=0;y<TRACE_H;y++)memset(&pixels[y][first],0,(TRACE_W-first)*sizeof(uint32_t));
    for(int k=0;k<3;k++)if(k!=focus)paint_trace(k,first);
    if(focus>=0)paint_trace(focus,first);
#if CONFIG_HMI_DIAG_LOG_INTERVAL_S > 0
    hmi_timeline_span(HMI_EVT_PAINT,start,first,TRACE_W-first);
#endif
}

static void draw_traces(lv_layer_t *l)
{
    const int left=l->_clip_area.x1-origin.x1-PLOT_L-HISTORY_DOT_R;
    const int right=l->_clip_area.x2-origin.x1-PLOT_L+HISTORY_DOT_R;
    if(right<0 || left>EVENT_WIDTH || l->_clip_area.y2<origin.y1+PLOT_T-HISTORY_DOT_R)return;
    const lv_area_t box={origin.x1+PLOT_L,origin.y1+PLOT_T-PLOT_PAD,
                         origin.x1+PLOT_R,origin.y1+PLOT_B+PLOT_PAD};
    lv_draw_image_dsc_t d;
    lv_draw_image_dsc_init(&d);
    d.src=&traces;
    lv_draw_image(l,&d,&box);
    /* Preserve the original live and single-sample markers. */
    for(int pass=0;pass<4;pass++){
        const int k=pass==3?focus:pass;
        if(k<0 || (pass<3 && k==focus))continue;
        const float *row=frame.row[k];
        const unsigned bit=1u<<(unit_mode==ENERGY_UNIT_A?k+3:k);
        for(int x=left>0?left:0;x<=right && x<TRACE_W;x++){
            if(row[x]<0 || (overlay.mask[x]&bit))continue;
            if(x==EVENT_WIDTH || ((x==0 || row[x-1]<0) && row[x+1]<0)){
                const pt_t p={PLOT_L+x,PLOT_T+(int)(row[x]+.5f)};
                circle(l,p,HISTORY_DOT_R,trace_color(k),0,0);
            }
        }
    }
}

static int fuse_row(unsigned fuse,float step)
{
    return PLOT_T+(int)(.5f+PLOT_H*(1-fuse/(3*step)));
}

static void draw_chart(lv_layer_t *l)
{
    GUI_PERF_COUNT(GUI_PERF_CHART_BUILDS);
    const bool amps=unit_mode==ENERGY_UNIT_A;
    const bool valid[]={state.valid_pv,state.valid_house,state.valid_grid};
    for(int j=0;j<3;j++){
        const int x=legend_x[j];
        const uint32_t color=amps || valid[j] || focus==j?trace_color(j):C_MUTED;
        line(l,(pt_t){x,LEGEND_Y},(pt_t){x+24,LEGEND_Y},color,focus==j?5:3);
    }
    for(int32_t k=0;k<4;k++){
        const int32_t y=PLOT_T+k*PLOT_H/3;
        line(l,(pt_t){PLOT_L,y},(pt_t){PLOT_R,y},k==(amps?3:2)?C_ZERO:C_RIM,1);
    }
    draw_average(l);
    if(amps){
        const int y=fuse_row(state.fuse_a,frame.step);
        for(int x=PLOT_L;x<PLOT_R;x+=10)rect(l,x,y,6,1,0,C_FUSE,LV_OPA_COVER,C_FUSE,0);
    }
    draw_traces(l);
}

/* True when a design rectangle meets the area being drawn: the body is drawn
 * once per invalid area and draw buffer band, so skip what cannot show. */
static bool drawn(const lv_layer_t *l,int32_t x,int32_t y,int32_t w,int32_t h)
{
    const lv_area_t *c=&l->_clip_area;
    return origin.x1+x<=c->x2&&origin.x1+x+w-1>=c->x1&&
           origin.y1+y<=c->y2&&origin.y1+y+h-1>=c->y1;
}

static void draw_body(lv_event_t *e)
{
    lv_layer_t *l=lv_event_get_layer(e);
    lv_obj_get_coords(body,&origin);
    origin.y1-=HEADER_H;
    if(drawn(l,10,CARD_TOP,421,CARD_H)){
        rect(l,10,CARD_TOP,421,CARD_H,7,C_CARD,LV_OPA_COVER,C_RIM,0);
        draw_flow(l);
    }
    if(drawn(l,441,CARD_TOP,349,CARD_H)){
        rect(l,441,CARD_TOP,349,CARD_H,7,C_CARD,LV_OPA_COVER,C_RIM,0);
        if(state.unit==ENERGY_UNIT_A)rect(l,455,216,322,1,0,C_RIM,LV_OPA_COVER,C_RIM,0);
    }
    if(drawn(l,10,CHART_TOP,780,CHART_H)){
        rect(l,10,CHART_TOP,780,CHART_H,7,C_CARD,LV_OPA_COVER,C_RIM,0);
        draw_interruptions(l);
        draw_chart(l);
    }
    if(drawn(l,0,FOOT_TOP,BODY_W,FOOT_H)){
        rect(l,0,FOOT_TOP,BODY_W,FOOT_H,0,C_HEADER,LV_OPA_COVER,C_HEADER,0);
        const int dividers[]={207,439,627};
        for(size_t i=0;i<3;i++)
            rect(l,dividers[i],FOOT_TOP+6,1,20,0,C_RIM,LV_OPA_COVER,0,0);
    }
}

/* ---- labels ----------------------------------------------------------------- */

/* Text placed by its design baseline; `align` anchors x (left, centre, right). */
static lv_obj_t *text(lv_obj_t *parent,const char *s,uint32_t color,const lv_font_t *font,
                      int32_t x,int32_t baseline,lv_text_align_t align,int32_t width)
{
    lv_obj_t *t=lv_label_create(parent);
    lv_label_set_text(t,s);
    lv_label_set_long_mode(t,LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_style_text_color(t,lv_color_hex(color),0);
    lv_obj_set_style_text_font(t,font,0);
    lv_obj_set_style_text_align(t,align,0);
    lv_obj_set_width(t,width);
    const int32_t left=align==LV_TEXT_ALIGN_CENTER?x-width/2:
                       align==LV_TEXT_ALIGN_RIGHT?x-width:x;
    const int32_t ascent=lv_font_get_line_height(font)-font->base_line;
    lv_obj_set_pos(t,left,baseline-ascent-(parent==body||parent==phase_panel?HEADER_H:0));
    return t;
}

/* LVGL invalidates an object on every style write, even an unchanged one, and
 * more than LV_INV_BUF_SIZE invalid areas turn into a full-screen redraw. The
 * view rewrites its labels every second, so write only what changes (#96). */
static void set_pos(lv_obj_t *o,int32_t x,int32_t y)
{
    if(lv_obj_get_style_x(o,0)!=x||lv_obj_get_style_y(o,0)!=y)lv_obj_set_pos(o,x,y);
}

static void set_width(lv_obj_t *o,int32_t w)
{
    if(lv_obj_get_style_width(o,0)!=w)lv_obj_set_width(o,w);
}

static void set_bg(lv_obj_t *o,uint32_t color)
{
    const lv_color_t c=lv_color_hex(color);
    if(!lv_color_eq(lv_obj_get_style_bg_color(o,0),c))lv_obj_set_style_bg_color(o,c,0);
}

/* Right-align on x at a design baseline; width as in text(). */
static void place_text(lv_obj_t *t,int32_t right,int32_t baseline,int32_t width)
{
    const lv_font_t *font=lv_obj_get_style_text_font(t,0);
    const int32_t ascent=lv_font_get_line_height(font)-font->base_line;
    set_pos(t,right-width,baseline-ascent-HEADER_H);
}

static void set_text(lv_obj_t *t,const char *s,uint32_t color)
{
    if(strcmp(lv_label_get_text(t),s))lv_label_set_text(t,s);
    const lv_color_t c=lv_color_hex(color);
    if(!lv_color_eq(lv_obj_get_style_text_color(t,0),c))lv_obj_set_style_text_color(t,c,0);
}

static void show(lv_obj_t *o,bool visible)
{
    if(lv_obj_has_flag(o,LV_OBJ_FLAG_HIDDEN)!=visible)return;
    if(visible)lv_obj_remove_flag(o,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(o,LV_OBJ_FLAG_HIDDEN);
}

static lv_obj_t *plain(lv_obj_t *parent,int32_t x,int32_t y,int32_t w,int32_t h)
{
    lv_obj_t *o=lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(o,x,y);
    lv_obj_set_size(o,w,h);
    return o;
}

static lv_obj_t *bar(lv_obj_t *parent,int32_t x,int32_t y,int32_t w,uint32_t color)
{
    lv_obj_t *o=plain(parent,x,y,w,5);
    lv_obj_set_style_radius(o,2,0);
    lv_obj_set_style_bg_color(o,lv_color_hex(color),0);
    lv_obj_set_style_bg_opa(o,LV_OPA_COVER,0);
    return o;
}

/* ---- render ------------------------------------------------------------------ */

static void fit_node_power(lv_obj_t *label, const char *text, const lv_font_t *preferred)
{
    const int32_t width = lv_obj_get_style_width(label, 0) - 4;
    const lv_font_t *font = preferred;
    if (lv_text_get_width(text, (uint32_t)strlen(text), font, 0) > width)
        font = &hmi_roboto_12;
    if (lv_text_get_width(text, (uint32_t)strlen(text), font, 0) > width)
        font = &hmi_roboto_10;
    if (lv_obj_get_style_text_font(label, 0) != font)
        lv_obj_set_style_text_font(label, font, 0);
}

/* The caption carries direction. Never render an uninstalled or missing
 * source as zero, or leave a stale power value beside its status. */
static void render_branch(lv_obj_t *caption,lv_obj_t *value,lv_obj_t *unit,const char *name,
                          energy_display_reading_t reading,uint8_t status,
                          bool installed,uint32_t color,energy_flow_t direction)
{
    char s[48];
    const bool live=installed&&energy_display_valid(reading);
    set_text(caption,name,installed?C_TEXT:C_GREY);
    show(unit,live);
    if(live){
        /* Drop the sign only when the direction is explicit in the caption. */
        const double watts=direction==ENERGY_FLOW_IDLE?reading.watts:fabs(reading.watts);
        (void)snprintf(s,sizeof s,"%.2f",watts==0.0?0.0:watts/1000.0);
    }else{
        (void)snprintf(s,sizeof s,"%s",installed?
            energy_source_word((energy_source_status_t)status):"Not installed");
        color=installed?status_text_color(status):C_GREY;
    }
    set_width(value,live?77:120);
    fit_node_power(value,s,live?&lv_font_montserrat_24:&hmi_roboto_14);
    set_text(value,s,color);
    if(live){
        const lv_font_t *font=lv_obj_get_style_text_font(value,0);
        const int width=lv_text_get_width(s,(uint32_t)strlen(s),font,0);
        set_pos(unit,98+width,lv_obj_get_style_y(unit,0));
    }
}

/* Rates and quality are authoritative. Only the text between two valid
 * readings can move. Never show an import value with an export caption. */
typedef struct {
    double shown,from,to;
    uint32_t start;
    bool valid,moving;
} digit_t;
static digit_t digits[3];

static energy_display_reading_t digit_target(int k,energy_display_reading_t r,bool allow)
{
    digit_t *v=&digits[k];
    const bool live=energy_display_valid(r);
    const bool move=allow && live && v->valid && v->shown*r.watts>0 &&
                    fabs(v->shown-r.watts)>=10;
    if(!move)*v=(digit_t){.shown=r.watts,.to=r.watts,.valid=live};
    else if(r.watts!=v->to){
        v->from=v->shown;
        v->to=r.watts;
        v->start=budget.last;
        v->moving=true;
    }
    r.watts=v->shown;
    return r;
}

static void digit_tick(uint32_t now)
{
    for(int k=0;k<3;k++){
        digit_t *v=&digits[k];
        if(!v->moving)continue;
        const float t=energy_frame_ready(&budget) && lv_timer_get_idle()>=20?
                      energy_curve_ease(now-v->start):1;
        v->moving=t<1;
        v->shown=v->moving?v->from+(v->to-v->from)*t:v->to;
        const energy_display_reading_t r={ENERGY_DISPLAY_VALID,v->shown};
        if(k==0)render_branch(pv_caption,pv_value,pv_unit,"Solar",r,state.status_pv,true,C_PV,ENERGY_FLOW_IDLE);
        else if(k==1){
            char s[32];
            energy_format_power(s,sizeof s,r);
            fit_node_power(house_value,s,&lv_font_montserrat_24);
            set_text(house_value,s,C_WHITE);
        }else{
            render_branch(grid_caption,grid_value,grid_unit,lv_label_get_text(grid_caption),
                          r,state.status_grid,true,C_GRID,state.flows.grid);
        }
    }
}

/* House ring: verified consumers as segments of the measured total. */
static void render_ring(const energy_display_data_t *d,draw_state_t *n)
{
    const size_t count=d->consumers?(d->consumer_count<ROWS?d->consumer_count:ROWS):0;
    for(size_t i=0;i<count;i++){
        double a,b;
        if(energy_ring_segment(d,i,RING_GAP_DEG,&a,&b))
            n->segment[n->segments++]=(segment_t){(int32_t)lround(a),(int32_t)lround(b),
                energy_consumer_slot_color(i,d->consumers[i].name)};
    }
}

/* CONSUMERS card (kW): rows in the given order, largest first. */
static void render_consumers(const energy_display_data_t *d)
{
    const bool available=energy_breakdown_available(d);
    const size_t count=d->consumers?(d->consumer_count<ROWS?d->consumer_count:ROWS):0;
    show(no_consumers,count==0);
    if(count==0)set_text(no_consumers,energy_consumers_empty_text(d->consumers_state),C_MUTED);
    for(size_t i=0;i<ROWS;i++){
        row_t *r=&rows[i];
        show(r->row,i<count);
        if(i>=count)continue;
        const energy_display_consumer_t *c=&d->consumers[i];
        const uint32_t color=energy_consumer_slot_color(i,c->name);
        set_bg(r->dot,color);
        set_text(r->name,c->name?c->name:"Unnamed",C_TEXT);
        char s[32];
        energy_format_power(s,sizeof s,c->power);
        fit_node_power(r->value,s,&hmi_roboto_14);
        set_text(r->value,s,energy_display_valid(c->power)?C_TEXT:C_MUTED);
        const double share=available?energy_consumer_share(d,i):-1;
        show(r->track,share>=0);
        show(r->fill,share>0);
        if(share>0){
            const int32_t width=(int32_t)lround(share*PHASE_BAR_W);
            set_width(r->fill,width<1?1:width);
            set_bg(r->fill,color);
        }
    }
}

static uint32_t load_color(energy_load_level_t level,uint32_t accent)
{
    return level==ENERGY_LOAD_OVER?C_INVALID:level==ENERGY_LOAD_HIGH?C_WARN:accent;
}

/* PHASES card: L1..L3 in the selected unit against the fuse. */
static void render_phases(const energy_display_data_t *d)
{
    char s[40];
    for(size_t i=0;i<ENERGY_PHASES;i++){
        phase_row_t *r=&phase_rows[i];
        const energy_phase_load_t p=energy_phase_load(d,i,unit_mode,phase_fuse_a);
        energy_format_phase_value(s,sizeof s,p,unit_mode);
        set_text(r->value,s,p.valid?C_TEXT:C_MUTED);
        energy_format_phase_share(s,sizeof s,p,unit_mode,phase_fuse_a);
        set_text(r->share,s,p.valid?C_AXIS:C_MUTED);
        set_text(r->name,i==0?"L1":i==1?"L2":"L3",p.valid?C_TEXT:C_MUTED);
        const int32_t width=(int32_t)lround((p.fraction<1.0?p.fraction:1.0)*PHASE_BAR_W);
        show(r->fill,p.valid&&p.fraction>0.0);
        if(p.valid&&p.fraction>0.0){
            set_width(r->fill,width<1?1:width);
            set_bg(r->fill,load_color(p.level,phase_colors[i]));
        }
    }
    energy_format_imbalance(s,sizeof s,d,unit_mode);
    set_text(phase_imbalance,s,energy_phase_imbalance(d,unit_mode,NULL)?C_CAPTION:C_MUTED);
    energy_format_fuse(s,sizeof s,unit_mode,phase_fuse_a);
    set_text(phase_fuse,s,C_UNIT);
    /* The toggle knob sits under the selected unit. */
    const bool amps=unit_mode==ENERGY_UNIT_A;
    set_pos(unit_knob,amps?48:2,lv_obj_get_style_y(unit_knob,0));
    set_text(unit_kw,"kW",amps?C_UNIT:C_WHITE);
    set_text(unit_a,"A",amps?C_WHITE:C_UNIT);
}

static bool render_events(const energy_display_data_t *d)
{
    static EXT_RAM_BSS_ATTR energy_overlay_t next;
    chart_sources=unit_mode==ENERGY_UNIT_A?56u:
        ((solar_enabled&&bound_pv?1u:0u)|(bound_house?2u:0u)|(bound_grid?4u:0u));
    chart_span=d->history_span==ENERGY_SPAN_1H?3600:d->history_span==ENERGY_SPAN_6H?21600:86400;
    chart_now=d->event_now;
    chart_utc=d->event_utc;
    if(d->events)displayed=*d->events;
    else displayed.count=0;
    energy_overlay_build(&next,&displayed,chart_now,chart_span,chart_sources);
    if(!memcmp(&next,&overlay,sizeof next))return false;
    overlay=next;
    /* A quality mask can hide or reveal an isolated dot at any plot edge.
     * Include the whole footprint drawn by circle(), including aspect correction. */
    const int32_t dot_height=hmi_panel_height(2*HISTORY_DOT_R+1);
    invalidate_design(PLOT_L-HISTORY_DOT_R,PLOT_T-HISTORY_DOT_R,
                      PLOT_R+HISTORY_DOT_R,PLOT_B-HISTORY_DOT_R+dot_height-1);
    return true;
}

static void event_time(char *s,uint32_t t)
{
    snprintf(s,20,"%02u:%02u:%02u",(unsigned)(t/3600%24),(unsigned)(t/60%60),(unsigned)(t%60));
}

static void show_detail(void)
{
    static const char *names[]={"Solar","House","Grid","L1","L2","L3"};
    const energy_event_t r=details.rows[detail_index];
    char a[20],b[20],s[256];
    event_time(a,r.start);
    event_time(b,r.end);
    const bool stale=r.status==ENERGY_DISPLAY_STALE;
    snprintf(s,sizeof s,"%s    %s    %u / %u\n%s - %s   (%s)     %us\n%s\n%s",
        names[r.source],stale?"OFFLINE":"INVALID",(unsigned)detail_index+1,(unsigned)details.count,
        a,r.end?b:"ongoing",detail_utc?"UTC":"uptime",(unsigned)((r.end?r.end:detail_now)-r.start),
        stale?"Stale data or connection lost":"Invalid reading",
        r.recovered?(stale?"Recovered - ONLINE":"Recovered - VALID"):
        r.end?"Recovery unconfirmed":"Open at time of tap");
    lv_label_set_text(info,s);
    show(popup,true);
}

static void popup_click(lv_event_t *event)
{
    product_ui_note_input();
    if(lv_event_get_user_data(event)&&details.count){
        detail_index=(detail_index+1)%details.count;
        show_detail();
    }else show(popup,false);
}

static void chart_click(lv_event_t *event)
{
    (void)event;
    product_ui_note_input();
    lv_indev_t *input=lv_indev_active();
    if(!input)return;
    lv_point_t p;
    lv_area_t area;
    lv_indev_get_point(input,&p);
    lv_obj_get_coords(body,&area);
    const int anchor=energy_band_nearest(&overlay,p.x-area.x1-PLOT_L);
    if(anchor<0)return;
    details.count=0;
    for(size_t i=0;i<displayed.count;i++){
        const energy_event_t r=displayed.rows[i];
        int left,right;
        if(!energy_event_band(r,chart_now,chart_span,chart_sources,&left,&right))continue;
        energy_widen_fill(&left,&right);
        if(anchor>=left && anchor<=right)energy_events_append(&details,r);
    }
    if(!details.count)return;
    detail_index=0;
    detail_now=chart_now;
    detail_utc=chart_utc;
    show_detail();
}

/* Moving labels, the average and the traces all use one clock snapshot. */
static void show_scale(unsigned fuse)
{
    const bool amps=unit_mode==ENERGY_UNIT_A;
    const float step=amps?frame.step:frame.step/1000;
    char s[20];
    for(int i=0;i<4;i++){
        const float v=((amps?3:2)-i)*step;
        (void)snprintf(s,sizeof s,v==roundf(v) || fabsf(v)>=100?"%.0f":"%.1f",(double)v);
        set_text(scale[i],s,C_AXIS);
    }
    if(amps){
        const int y=fuse_row(fuse,frame.step);
        place_text(fuse_tag,PLOT_R-2,y-3<PLOT_T+10?y+11:y-3,120);
    }
}

static void show_average(void)
{
    average_row=(int)(frame.average+.5f);
    if(average_row)set_pos(average_flag,AVG_X,average_row-AVG_HALF-HEADER_H);
}

static void project_history(const draw_state_t *n)
{
    const bool amps=n->unit==ENERGY_UNIT_A;
    end_frame.step=amps?n->amp_step:n->step;
    end_frame.average=n->average_y;
    for(int k=0;k<3;k++){
        float y[ENERGY_CHART_POINTS]={0};
        const unsigned source=amps?k+3:k;
        for(size_t i=0;i<n->history_points;i++){
            const energy_display_reading_t r=series_value(&n->history[i],source);
            if(!(chart_sources&(1u<<source)) || !energy_display_valid(r))y[i]=-1;
            else y[i]=(amps?energy_current_y(r.watts,n->amp_step,0,PLOT_H*256):
                           energy_chart_y(r.watts,n->step,0,PLOT_H*256))/256.f;
        }
        energy_curve_project(end_frame.row[k],y,n->history_points);
    }
}

static void chart_tick(uint32_t now)
{
    if(!chart_moving)return;
    const float t=energy_curve_ease(now-chart_start);
    if(t==1){
        frame=end_frame;
        chart_moving=false;
    }else{
        /* The projected heights are proportional to 1/step. */
        frame.step=start_frame.step==end_frame.step?end_frame.step:
                   1/((1-t)/start_frame.step+t/end_frame.step);
        frame.average=start_frame.average+(end_frame.average-start_frame.average)*t;
        for(int k=0;k<3;k++)
            for(int x=chart_first;x<TRACE_W;x++)
                frame.row[k][x]=energy_curve_mix(start_frame.row[k],end_frame.row[k],x,scroll_px,t);
    }
    if(start_frame.step!=end_frame.step)show_scale(state.fuse_a);
    const int old=average_row;
    show_average();
    if(old!=average_row){
        invalidate_design(PLOT_L,old,PLOT_R,old+1);
        invalidate_design(PLOT_L,average_row,PLOT_R,average_row+1);
    }
    paint_traces(chart_first);
    invalidate_design(PLOT_L+chart_first-5,PLOT_T-5,PLOT_R+5,PLOT_B+5);
}

static void update_chart(const draw_state_t *n,energy_state_diff_t diff,bool continuous,
                         float dx,bool mask_changed)
{
    const bool all=diff.mask&(ENERGY_DIFF_FULL|ENERGY_DIFF_CHART_ALL);
    if(!all && !(diff.mask&ENERGY_DIFF_CHART_TAIL) && state.average_y==n->average_y &&
       !(chart_moving && !continuous)){
        if(mask_changed)paint_traces(0);
        return;
    }
#if CONFIG_HMI_DIAG_LOG_INTERVAL_S > 0
    const uint64_t start=hmi_timeline_begin();
#endif
    project_history(n);
    /* A tangent depends on the next neighbour. Include two segments and
     * the adjacent antialias column in a last-bucket update. */
    chart_first=all || chart_moving || dx || diff.first_point<=2?0:
        energy_chart_x(diff.first_point-2,n->history_points,0,EVENT_WIDTH)-1;
    const bool animate=continuous && !(diff.mask&ENERGY_DIFF_FULL) &&
        state.history_points==ENERGY_CHART_POINTS && n->history_points==ENERGY_CHART_POINTS &&
        state.fuse_a==n->fuse_a && (!!state.average_y==!!n->average_y) &&
        (frame.step!=end_frame.step || frame.average!=end_frame.average ||
         memcmp(frame.row,end_frame.row,sizeof frame.row)!=0);
    if(animate){
        start_frame=frame;
        chart_start=budget.last;
        scroll_px=dx;
        chart_moving=true;
        if(mask_changed)paint_traces(0);
    }else{
        if(chart_moving)invalidate_design(PLOT_L-5,PLOT_T-5,PLOT_R+5,PLOT_B+5);
        chart_moving=false;
        frame=end_frame;
        show_scale(n->fuse_a);
        show_average();
        paint_traces(mask_changed?0:chart_first);
    }
#if CONFIG_HMI_DIAG_LOG_INTERVAL_S > 0
    if(dx || all)hmi_timeline_span(HMI_EVT_CHART,start,dx!=0,animate);
#endif
}

static void update_legend(const draw_state_t *n)
{
    const bool amps=n->unit==ENERGY_UNIT_A;
    lv_obj_t *labels[]={legend_pv,legend_house,legend_grid};
    const bool valid[]={n->valid_pv,n->valid_house,n->valid_grid};
    const char *names[]={"Solar","House","Grid","L1","L2","L3"};
    for(int k=0;k<3;k++){
        const uint32_t color=focus==k?trace_color(k):
            focus<0 && (amps || valid[k])?C_CAPTION:C_MUTED;
        set_text(labels[k],names[amps?k+3:k],color);
    }
}

static void legend_click(lv_event_t *event)
{
    product_ui_note_input();
    const int k=(int)(uintptr_t)lv_event_get_user_data(event);
    if(!(chart_sources&(1u<<(unit_mode==ENERGY_UNIT_A?k+3:k))))return;
    focus=focus==k?-1:k;
    update_legend(&state);
    paint_traces(0);
    invalidate_design(340,LEGEND_Y-6,658,LEGEND_Y+6);
    invalidate_design(PLOT_L-5,PLOT_T-5,PLOT_R+5,PLOT_B+5);
}

static void render_history(const energy_display_data_t *d,draw_state_t *n)
{
    n->step=energy_chart_step(d);
    const size_t count=d->history?(d->history_count<ENERGY_CHART_POINTS?
                                   d->history_count:ENERGY_CHART_POINTS):0;
    /* The points span the whole axis; bench design data has 24, live 48. */
    n->history_points=count<ENERGY_HISTORY_HOURS?ENERGY_HISTORY_HOURS:count;
    for(size_t i=0;i<count;i++)n->history[n->history_points-count+i]=d->history[i];
    set_text(chart_title,energy_span_title(d->history_span),C_TEXT);
    for(size_t i=0;i<5;i++)set_text(axis[i],energy_span_label(d->history_span,i),C_AXIS);
    const bool amps=unit_mode==ENERGY_UNIT_A;
    n->unit=(uint8_t)unit_mode;
    n->fuse_a=energy_fuse_amps(phase_fuse_a);
    n->amp_step=amps?energy_current_step(n->history,n->history_points,phase_fuse_a):0;
    const energy_display_reading_t mean=energy_chart_average(d,amps);
    const bool reference=(amps||bound_house)&&energy_display_valid(mean);
    show(average_tag,reference);
    show(average_flag,reference);
    if(reference){
        char caption[32];
        n->average_y=amps?energy_current_y(mean.watts,n->amp_step,PLOT_T,PLOT_B-PLOT_T):
                          energy_chart_y(mean.watts,n->step,PLOT_T,PLOT_B-PLOT_T);
        set_text(average_tag,amps?"Phase AVG":"House AVG",C_AVERAGE);
        (void)snprintf(caption,sizeof caption,"%.2f",amps?mean.watts:mean.watts/1000.0);
        set_text(average_value,caption,C_AVERAGE);
    }
    set_text(chart_unit,amps?"A":"kW",C_UNIT);
    update_legend(n);
    show(fuse_tag,amps);
    if(amps){
        char s[16];
        (void)snprintf(s,sizeof s,"FUSE %u A",(unsigned)n->fuse_a);
        set_text(fuse_tag,s,C_FUSE);
    }
}

/* A value change can move markers even when the timer hasn't ticked.
 * Repaint only their previous and next footprints on sparse tracks. */
static void invalidate_spacing(path_t a,path_t b)
{
    energy_damage_t damage={0};
    const uint32_t area=(2*PULSE_PAD+1)*energy_cable_length(a.p,a.n);
    if(pulse_pending||
       !energy_damage_add(&damage,a.p,a.n,a.flow,a.spacing,painted_phase+a.shift)||
       !energy_damage_add(&damage,b.p,b.n,b.flow,b.spacing,flow_phase.phase+b.shift)||
       !energy_damage_worthwhile(&damage,area)){
        invalidate_track(a.p,a.n,PULSE_PAD);
        return;
    }
    for(size_t i=0;i<damage.count;i++){
        const energy_box_t box=damage.box[i];
        invalidate_design(box.x1,box.y1,box.x2,box.y2);
    }
}

/* Topology changes take the full fallback. With fixed topology a path has
 * identical bounds in both directions, including endpoints, arrows and bus. */
static void invalidate_link(const pt_t *points,size_t count)
{
    invalidate_track(points,count,9);
}

static void invalidate_node(pt_t c)
{
    invalidate_design(c.x-32,c.y-36,c.x+36,c.y+36);
}

enum { AVERAGE_BAND_HEIGHT=9 };
static int32_t average_band(int32_t y)
{
    /* Keep neighbouring antialiased plot pixels in the same redraw. */
    return y?y-(y-1)%AVERAGE_BAND_HEIGHT:0;
}

static void invalidate_changes(const draw_state_t *old,const draw_state_t *now,
                               bool continuous,float dx,bool mask_changed,bool sources_changed)
{
    energy_state_diff_t diff=state_valid?energy_draw_state_diff(old,now):
        (energy_state_diff_t){.mask=ENERGY_DIFF_FULL};
    if(sources_changed)diff.mask|=ENERGY_DIFF_CHART_ALL;
    update_chart(now,diff,continuous,dx,mask_changed);
    /* Refresh the bands around the old and new mean.
     * If both rows fall in one band, request it just once. */
    if(!(diff.mask&(ENERGY_DIFF_FULL|ENERGY_DIFF_CHART_ALL))&&old->average_y!=now->average_y){
        const int32_t a=average_band(old->average_y),b=average_band(now->average_y);
        /* Include the second row of a dash starting on the band boundary. */
        if(a)invalidate_design(PLOT_L,a,PLOT_R,a+AVERAGE_BAND_HEIGHT);
        if(b&&b!=a)invalidate_design(PLOT_L,b,PLOT_R,b+AVERAGE_BAND_HEIGHT);
        if(!old->average_y||!now->average_y)
            invalidate_design(AVG_KEY_X,LEGEND_Y,AVG_KEY_X+AVG_KEY_W,LEGEND_Y+1);
    }
    if(!diff.mask)return;
    if(diff.mask&ENERGY_DIFF_FULL){
        GUI_PERF_FULL((uint32_t)lv_obj_get_width(body)*(uint32_t)lv_obj_get_height(body));
        lv_obj_invalidate(body);
        return;
    }
    if(diff.mask&ENERGY_DIFF_PV)invalidate_node(PV_C);
    if(diff.mask&ENERGY_DIFF_GRID)invalidate_node(GRID_C);
    if(diff.mask&ENERGY_DIFF_BATTERY)invalidate_node(BAT_C);
    if(diff.mask&ENERGY_DIFF_PV_PATH)invalidate_link(PV_PATH,3);
    if(diff.mask&ENERGY_DIFF_GRID_PATH)invalidate_link(GRID_PATH,3);
    if(diff.mask&ENERGY_DIFF_BATTERY_PATH)invalidate_link(BAT_PATH,2);
    if(diff.mask&ENERGY_DIFF_LOAD_PATH)invalidate_link(LOAD_PATH,2);
    if(flow_active(old->flows)!=flow_active(now->flows))
        invalidate_design(JUNCTION.x-10,JUNCTION.y-10,JUNCTION.x+10,JUNCTION.y+10);
    /* Consumer rows are LVGL children. Their labels, visibility, color and
     * dimensions already invalidate the changed and removed rows. */
    if(diff.mask&ENERGY_DIFF_CARD)invalidate_design(441,CARD_TOP,789,CARD_TOP+CARD_H-1);
    if((diff.mask&ENERGY_DIFF_LEGEND)&&!(diff.mask&ENERGY_DIFF_CHART_ALL))
        invalidate_design(340,LEGEND_Y-6,658,LEGEND_Y+6);
    if((diff.mask&ENERGY_DIFF_PULSES)||grid_shift(old)!=grid_shift(now)){
        path_t before[4],after[4];
        const size_t nb=pulse_paths(old,before),na=pulse_paths(now,after);
        for(size_t i=0;i<nb;i++)
            for(size_t j=0;j<na;j++)
                if(before[i].p==after[j].p&&before[i].flow==after[j].flow&&
                   (before[i].spacing!=after[j].spacing||before[i].shift!=after[j].shift))
                    invalidate_spacing(before[i],after[j]);
    }
    if(diff.mask&ENERGY_DIFF_RING){
        const pt_t c=HOUSE_C;
        const int32_t r=HOUSE_RADIUS+2;
        const int32_t ry=hmi_panel_height(r)+1;
        /* Leave the centre untouched for changes to the annulus alone.
         * The inner square is fully inside its 73 px inner radius. */
        if(old->valid_house!=now->valid_house){
            invalidate_design(c.x-r,c.y-ry,c.x+r,c.y+ry);
        }else{
            invalidate_design(c.x-r,c.y-ry,c.x+r,c.y-52);
            invalidate_design(c.x-r,c.y+52,c.x+r,c.y+ry);
            invalidate_design(c.x-r,c.y-51,c.x-49,c.y+51);
            invalidate_design(c.x+49,c.y-51,c.x+r,c.y+51);
        }
    }
    /* Chart card interior; series may be drawn past the plot edges by their width. */
    enum { CHART_Y1=CHART_TOP+2, CHART_Y2=PLOT_B+8, CHART_X2=PLOT_R+6 };
    if(diff.mask&ENERGY_DIFF_CHART_ALL){
        invalidate_design(10,CHART_Y1,789,CHART_Y2);
    }else if(diff.mask&ENERGY_DIFF_CHART_TAIL){
        /* Only the data area moves. The title, legend and average label
         * invalidate separately. Include the incoming segment and its edges. */
        const size_t from=diff.first_point>2?diff.first_point-2:0;
        invalidate_design(energy_chart_x(from,now->history_points,PLOT_L,PLOT_R-PLOT_L)-6,
                          PLOT_T-6,CHART_X2,PLOT_B+6);
    }
}

static void render_counter(lv_obj_t *label,const char *name,energy_display_quantity_t q,uint32_t accent)
{
    char value[24],s[48];
    energy_format_kwh(value,sizeof value,q);
    (void)snprintf(s,sizeof s,"%s  %s kWh",name,value);
    fit_node_power(label,s,&hmi_roboto_14);
    set_text(label,s,energy_quantity_valid(q)&&q.value>=0?accent:C_MUTED);
}

void energy_overview_render(const energy_display_data_t *d)
{
    if(!body)return;
    const energy_display_data_t empty={0};
    if(!d)d=&empty;
#if !CONFIG_HMI_DEVELOPMENT_SIMULATOR
    if(d->simulated)d=&empty;
#endif
    /* Rendering holds the LVGL lock. Keep the two chart-sized scratch
     * objects off the startup and LVGL task stacks. */
    static EXT_RAM_BSS_ATTR energy_display_hour_t pv_free[ENERGY_CHART_POINTS];
    energy_display_data_t masked=energy_apply_battery_setting(d,battery_enabled);
    masked=energy_apply_solar_setting(&masked,solar_enabled,pv_free);
    masked.pv=energy_bound_power(masked.pv,bound_pv);
    masked.grid=energy_bound_power(masked.grid,bound_grid);
    masked.house=energy_bound_power(masked.house,bound_house);
    /* Consumers largest first; the house ring follows the same order. */
    static energy_display_consumer_t by_power[ROWS];
    const size_t consumers=energy_consumers_by_power(&masked,by_power,ROWS);
    masked.consumers=consumers?by_power:NULL;
    masked.consumer_count=consumers;
    d=&masked;
    static EXT_RAM_BSS_ATTR draw_state_t n;
    memset(&n,0,sizeof n);
    n.battery=d->battery_installed;
    n.solar=solar_enabled;
    n.flows=energy_flows(d->delayed?NULL:d);
    n.valid_pv=energy_display_valid(d->pv);
    n.valid_grid=energy_display_valid(d->grid);
    n.valid_battery=energy_display_valid(d->battery);
    n.valid_house=energy_display_valid(d->house);
    n.status_pv=(uint8_t)energy_source_status(bound_pv,d->pv);
    n.status_grid=(uint8_t)energy_source_status(bound_grid,d->grid);
    n.status_house=(uint8_t)energy_source_status(bound_house,d->house);
    n.status_battery=(uint8_t)energy_source_status(n.battery,d->battery);
    const energy_density_t density=energy_density(d,grid_limit_w);
    n.spacing_pv=density.pv;
    n.spacing_grid=density.grid;
    n.spacing_battery=density.battery;
    n.spacing_house=density.house;
    show(no_flow_data,!energy_any_power_available(d));
    n.soc=energy_battery_soc(d);
    const char *grid=n.flows.grid==ENERGY_FLOW_FROM_BUS?"Grid export":
                     n.flows.grid==ENERGY_FLOW_TO_BUS?"Grid import":"Grid";
    const char *battery=n.flows.battery==ENERGY_FLOW_FROM_BUS?"Charging":
                        n.flows.battery==ENERGY_FLOW_TO_BUS?"Discharging":n.valid_battery?"Battery idle":"Battery";
    const uint32_t before=chart_now;
    const unsigned sources=chart_sources;
    const uint32_t span=chart_span;
    const bool utc=chart_utc;
    const bool mask_changed=render_events(d);
    const bool same_view=chart_sources==sources && span==chart_span && utc==chart_utc;
    if(sources!=chart_sources)focus=-1;
    const bool continuous=same_view && budget.sampled && before && chart_now>=before &&
                          chart_now-before<=2 && energy_overview_on_screen() && !d->delayed;
    const float dx=continuous?energy_curve_scroll(before,chart_now,chart_span):0;
    const bool numbers=continuous && !dx && energy_frame_ready(&budget) && lv_timer_get_idle()>=20;
    const energy_display_reading_t pv=digit_target(0,d->pv,numbers);
    const energy_display_reading_t house=digit_target(1,d->house,numbers);
    const energy_display_reading_t exchange=digit_target(2,d->grid,numbers && n.flows.grid==state.flows.grid);
    render_branch(pv_caption,pv_value,pv_unit,"Solar",pv,n.status_pv,n.solar,d->delayed?C_WARN:C_PV,ENERGY_FLOW_IDLE);
    render_branch(grid_caption,grid_value,grid_unit,grid,exchange,n.status_grid,true,d->delayed?C_WARN:C_GRID,n.flows.grid);
    render_branch(bat_caption,bat_value,bat_unit,battery,d->battery,n.status_battery,n.battery,d->delayed?C_WARN:C_BATTERY,n.flows.battery);

    char s[48];
    if(n.soc>=0)(void)snprintf(s,sizeof s,"%d%%",n.soc);
    else (void)snprintf(s,sizeof s,"--");
    set_text(bat_soc,s,n.soc>=0?C_WHITE:C_MUTED);
    energy_format_power(s,sizeof s,house);
    fit_node_power(house_value,s,&lv_font_montserrat_24);
    set_text(house_value,s,n.valid_house?(d->delayed?C_WARN:C_WHITE):C_MUTED);
    set_text(house_state,energy_source_word((energy_source_status_t)n.status_house),
             status_text_color(n.status_house));

    render_ring(d,&n);
    const bool amps=unit_mode==ENERGY_UNIT_A;
    set_text(card_title,amps?"Phases":"Consumers",C_TEXT);
    show(list,!amps);
    show(phase_panel,amps);
    render_consumers(d);
    render_phases(d);

    render_counter(foot_pv,"Solar today",d->pv_today,C_PV);
    render_counter(foot_house,"House today",d->house_today,C_HOUSE);
    render_counter(foot_high,"VT",d->tariff_high,C_FOOTER);
    render_counter(foot_low,"NT",d->tariff_low,C_FOOTER);
    render_history(d,&n);
    show(sim_label,d->simulated);

    invalidate_changes(&state,&n,continuous,dx,mask_changed,sources!=chart_sources);
    state=n;
    state_valid=true;
}

#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
static void cycle_bench(lv_event_t *event)
{
    (void)event;
    product_ui_note_input();
    energy_live_next_case();
}
#else
static void cycle_span(lv_event_t *event)
{
    (void)event;
    product_ui_note_input();
    energy_live_next_span();
}
#endif

static void select_unit(lv_event_t *event)
{
    product_ui_note_input();
    energy_overview_select_unit((bool)(uintptr_t)lv_event_get_user_data(event));
    energy_live_refresh();
}

void energy_overview_select_unit(bool amps)
{
    unit_mode=amps?ENERGY_UNIT_A:ENERGY_UNIT_KW;
}

void energy_overview_configure_phase_fuse(uint32_t amps)
{
    phase_fuse_a=energy_fuse_amps(amps);
}

void energy_overview_configure_solar(bool shown)
{
    solar_enabled=shown;
}

void energy_overview_configure_battery(bool enabled)
{
    battery_enabled=enabled;
}

void energy_overview_configure_grid_limit(uint32_t watts)
{
    if(watts)grid_limit_w=watts;
}

void energy_overview_configure_power(bool pv,bool grid,bool house)
{
    bound_pv=pv;
    bound_grid=grid;
    bound_house=house;
}

void energy_overview_create(lv_obj_t *parent)
{
    body=plain(parent,0,0,BODY_W,BODY_H);
    lv_display_add_event_cb(lv_obj_get_display(body),finish_refresh,LV_EVENT_REFR_READY,NULL);
    lv_obj_add_event_cb(body,draw_body,LV_EVENT_DRAW_MAIN,NULL);

    const lv_font_t *f8=&hmi_roboto_8,*f10=&hmi_roboto_10;
    const lv_font_t *f12=&hmi_roboto_12,*f14=&hmi_roboto_14;
    const lv_font_t *f16=&hmi_roboto_16,*f18=&hmi_roboto_18;
    const lv_text_align_t mid=LV_TEXT_ALIGN_CENTER,left=LV_TEXT_ALIGN_LEFT,right=LV_TEXT_ALIGN_RIGHT;

    /* Fixed slots. Caption above, power or source status below each line. */
    pv_caption=text(body,"Solar",C_TEXT,f14,92,FLOW_TOP-13,left,120);
    grid_caption=text(body,"Grid",C_TEXT,f14,92,FLOW_BOTTOM-13,left,120);
    bat_caption=text(body,"Battery",C_TEXT,f14,92,FLOW_MID-13,left,120);
    pv_unit=text(body,"kW",C_PV,f14,165,FLOW_TOP+29,left,34);
    pv_value=text(body,"",C_MUTED,&lv_font_montserrat_24,92,FLOW_TOP+29,left,120);
    grid_unit=text(body,"kW",C_GRID,f14,165,FLOW_BOTTOM+29,left,34);
    grid_value=text(body,"",C_MUTED,&lv_font_montserrat_24,92,FLOW_BOTTOM+29,left,120);
    bat_unit=text(body,"kW",C_BATTERY,f14,165,FLOW_MID+29,left,34);
    bat_value=text(body,"",C_MUTED,&lv_font_montserrat_24,92,FLOW_MID+29,left,120);
    bat_soc=text(body,"--",C_MUTED,f14,52,171,mid,44);
    house_value=text(body,"-- kW",C_MUTED,&lv_font_montserrat_24,HOUSE_C.x,198,mid,HOUSE_LABEL_W);
    text(body,"House",C_MUTED,f16,HOUSE_C.x,220,mid,HOUSE_LABEL_W);
    house_state=text(body,"",C_MUTED,f12,HOUSE_C.x,236,mid,HOUSE_LABEL_W);
    no_flow_data=text(body,"NO LIVE DATA",C_MUTED,f12,HOUSE_C.x,278,mid,140);

    /* Top-right card: consumers largest first in kW, phases against the fuse in A. */
    card_title=text(body,"CONSUMERS",C_TEXT,f18,455,76,left,200);
    list=plain(body,441,84-HEADER_H,349,CARD_TOP+CARD_H-84-5);
    lv_obj_add_flag(list,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(list,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(list,LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list,LV_SCROLLBAR_MODE_AUTO);
    no_consumers=text(list,"No consumer data",C_MUTED,f14,32,17,left,280);
    for(size_t i=0;i<ROWS;i++){
        row_t *r=&rows[i];
        r->row=plain(list,0,(int32_t)i*ROW_H,349,ROW_H);
        r->dot=plain(r->row,15,8,9,hmi_panel_height(9));
        lv_obj_set_style_radius(r->dot,LV_RADIUS_CIRCLE,0);
        lv_obj_set_style_bg_opa(r->dot,LV_OPA_COVER,0);
        r->name=text(r->row,"",C_TEXT,f14,32,17,left,200);
        r->value=text(r->row,"",C_TEXT,f14,335,17,right,72);
        r->track=bar(r->row,32,25,PHASE_BAR_W,C_BAR);
        r->fill=bar(r->row,32,25,0,C_HOUSE);
        show(r->row,false);
    }
    /* The phase panel spans the body, without input, so it keeps body coordinates. */
    phase_panel=plain(body,0,0,BODY_W,BODY_H);
    for(size_t i=0;i<ENERGY_PHASES;i++){
        phase_row_t *r=&phase_rows[i];
        const int32_t y=PHASE_ROW_Y+(int32_t)i*PHASE_ROW_H;
        r->dot=plain(phase_panel,456,y+8-HEADER_H,9,hmi_panel_height(9));
        lv_obj_set_style_radius(r->dot,LV_RADIUS_CIRCLE,0);
        lv_obj_set_style_bg_color(r->dot,lv_color_hex(phase_colors[i]),0);
        lv_obj_set_style_bg_opa(r->dot,LV_OPA_COVER,0);
        r->name=text(phase_panel,"",C_TEXT,f14,473,y+17,left,40);
        r->value=text(phase_panel,"",C_MUTED,f14,640,y+17,right,120);
        r->share=text(phase_panel,"",C_MUTED,f12,776,y+17,right,130);
        r->track=bar(phase_panel,473,y+25-HEADER_H,PHASE_BAR_W,C_BAR);
        r->fill=bar(phase_panel,473,y+25-HEADER_H,0,phase_colors[i]);
        show(r->fill,false);
    }
    phase_imbalance=text(phase_panel,"",C_MUTED,f14,473,240,left,180);
    phase_fuse=text(phase_panel,"",C_UNIT,f12,776,240,right,140);
    show(phase_panel,false);

    /* kW | A: consumers and power, or phases and current, in the card and the chart. */
    lv_obj_t *toggle=plain(body,TOGGLE_X,TOGGLE_Y-HEADER_H,TOGGLE_W,TOGGLE_H);
    lv_obj_set_style_radius(toggle,TOGGLE_H/2,0);
    lv_obj_set_style_bg_color(toggle,lv_color_hex(C_NODE),0);
    lv_obj_set_style_bg_opa(toggle,LV_OPA_COVER,0);
    lv_obj_set_style_border_color(toggle,lv_color_hex(C_RIM),0);
    lv_obj_set_style_border_width(toggle,1,0);
    unit_knob=plain(toggle,2,2,46,TOGGLE_H-4);
    lv_obj_set_style_radius(unit_knob,(TOGGLE_H-4)/2,0);
    lv_obj_set_style_bg_color(unit_knob,lv_color_hex(C_RIM),0);
    lv_obj_set_style_bg_opa(unit_knob,LV_OPA_COVER,0);
    unit_kw=text(toggle,"kW",C_WHITE,f12,25,17,mid,40);
    unit_a=text(toggle,"A",C_UNIT,f12,71,17,mid,40);
    for(uintptr_t amps=0;amps<2;amps++){
        lv_obj_t *half=plain(toggle,(int32_t)amps*(TOGGLE_W/2),0,TOGGLE_W/2,TOGGLE_H);
        lv_obj_add_flag(half,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(half,8);
        lv_obj_add_event_cb(half,select_unit,LV_EVENT_CLICKED,(void *)amps);
    }

    /* Chart labels follow the time base; lines and grid are drawn in draw_chart(). */
    chart_title=text(body,energy_span_title(ENERGY_SPAN_24H),C_TEXT,f18,23,CHART_TOP+24,left,145);
    average_tag=text(body,"",C_AVERAGE,f14,AVG_KEY_X+AVG_KEY_W+7,LEGEND_Y+4,left,137);
    show(average_tag,false);
    legend_pv=text(body,"Solar",C_CAPTION,f14,376,LEGEND_Y+4,left,70);
    legend_house=text(body,"House",C_CAPTION,f14,510,LEGEND_Y+4,left,70);
    legend_grid=text(body,"Grid",C_CAPTION,f14,659,LEGEND_Y+4,left,70);
    chart_unit=text(body,"kW",C_UNIT,f10,PLOT_L-23,PLOT_T-10,left,30);
    fuse_tag=text(body,"",C_FUSE,f8,PLOT_R-2,PLOT_T,right,120);
    show(fuse_tag,false);
    for(size_t i=0;i<4;i++)scale[i]=text(body,"",C_AXIS,f14,PLOT_L-7,PLOT_T+5+(PLOT_B-PLOT_T)*(int32_t)i/3,right,40);
    for(size_t i=0;i<5;i++)
        axis[i]=text(body,energy_span_label(ENERGY_SPAN_24H,i),C_AXIS,f10,PLOT_L+EVENT_WIDTH*(int32_t)i/4,PLOT_B+10,
                     i==0?left:i==4?right:mid,44);

    /* Created after both axes so the entire flag, including the tip, is on top. */
    average_flag=plain(body,AVG_X,PLOT_T-AVG_HALF-HEADER_H,AVG_W,2*AVG_HALF+1);
    lv_obj_add_event_cb(average_flag,draw_average_flag,LV_EVENT_DRAW_MAIN,NULL);
    average_value=text(average_flag,"",C_AVERAGE,f12,19,AVG_HALF+5,mid,38);
    show(average_flag,false);

    /* Footer day counters. */
    foot_pv=text(body,"",C_PV,f14,14,FOOT_TEXT,left,190);
    foot_house=text(body,"",C_HOUSE,f14,220,FOOT_TEXT,left,214);
    foot_high=text(body,"",C_FOOTER,f14,453,FOOT_TEXT,left,169);
    foot_low=text(body,"",C_FOOTER,f14,642,FOOT_TEXT,left,154);
    sim_label=text(body,"SIMULATION - NOT LIVE",C_WARN,f12,239,CHART_TOP+40,mid,170);

#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
    /* Bench only: tap the flow card to cycle the demonstration cases. */
    lv_obj_t *next=plain(body,10,CARD_TOP-HEADER_H,421,CARD_H);
    lv_obj_add_flag(next,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(next,cycle_bench,LV_EVENT_CLICKED,NULL);
#else
    /* Live: tap the chart title to switch the time base (1 h, 6 h, 24 h). */
    lv_obj_t *base=plain(body,10,CHART_TOP+10-HEADER_H,240,32);
    lv_obj_add_flag(base,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(base,cycle_span,LV_EVENT_CLICKED,NULL);
#endif

    for(int k=0;k<3;k++){
        lv_obj_t *key=plain(body,legend_x[k]-12,CHART_TOP-HEADER_H,118,43);
        lv_obj_add_flag(key,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(key,legend_click,LV_EVENT_CLICKED,(void *)(uintptr_t)k);
    }
    focus=-1;
    memset(&overlay,0,sizeof overlay);
    lv_obj_t *hit=plain(body,PLOT_L,PLOT_T-HEADER_H,EVENT_WIDTH+1,PLOT_B-PLOT_T+1);
    lv_obj_add_flag(hit,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(hit,chart_click,LV_EVENT_CLICKED,NULL);
    popup=plain(body,210,90,380,164);
    lv_obj_set_style_bg_color(popup,lv_color_hex(C_NODE),0);
    lv_obj_set_style_bg_opa(popup,LV_OPA_COVER,0);
    lv_obj_set_style_radius(popup,12,0);
    lv_obj_set_style_border_width(popup,1,0);
    lv_obj_set_style_border_color(popup,lv_color_hex(C_RIM),0);
    info=text(popup,"",C_TEXT,f14,190,28,mid,370);
    lv_obj_set_style_text_line_space(info,6,0);
    for(int i=0;i<2;i++){
        lv_obj_t *button=plain(popup,i*190,113,190,50);
        text(button,i?"Next event":"Close",C_HOUSE,f14,95,30,mid,170);
        lv_obj_add_flag(button,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(button,popup_click,LV_EVENT_CLICKED,i?popup:NULL);
    }
    show(popup,false);

    state_valid=false;
    energy_display_data_t d={0};
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
    d.simulated=true;
#endif
    energy_overview_render(&d);
    animation_timer=lv_timer_create(animate_flow,CONFIG_HMI_ENERGY_ANIMATION_PERIOD_MS,NULL);
}

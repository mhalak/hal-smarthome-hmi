/* Energy Overview V3 (hmi/docs/design/energy_overview_v3.md).
 * Geometry follows the native 800 x 480 layout derived from the reference artwork in hmi/assets/design:
 * coordinates below are design (screen) pixels; the body starts under the
 * 43 px shared header. Presentation rules live in energy_overview_model.h.
 */
#include "energy_overview.h"
#include "energy_roboto.inc"
#include "hmi_view_header.h"
#include "hmi_panel_geometry.h"
#include "energy_events.h"
#include <stdlib.h>
#include "energy_overview_model.h"
#include "energy_phase.h"
#include "energy_flow_phase.h"
#include "energy_damage.h"
#include "energy_cull.h"
#include "energy_draw_state.h"
#include "sdkconfig.h"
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
    C_BG=0x10171F, C_HEADER=0x202B37, C_CARD=0x151E28, C_RIM=0x344251,
    C_NODE=0x1D2835, C_RING_FILL=0x202D3A, C_RING_TRACK=0x374653,
    C_BAR=0x354150, C_JUNCTION=0xD1DCE6, C_TEXT=0xEEEEEE, C_WHITE=0xFFFFFF,
    C_CAPTION=0xDDDDDD, C_MUTED=0xA9BCCB, C_AXIS=0xB6C1CB, C_UNIT=0x9EAFBD,
    C_ZERO=0xA7B6C4, C_FOOTER=0xC2CCD5, C_ICON=0xF2F5F8, C_WARN=0xEDAA53,
    C_PV=0xEDC35B, C_HOUSE=0x49BDE9, C_GRID=0x65D2A7, C_BATTERY=0xA6A0FA,
    /* Source status: offline is amber, invalid red, no data a dashed rim. */
    C_OFFLINE=0xEDAA53, C_INVALID=0xE5534B, C_DASH=0x6B7C8D,
    /* Phases L1..L3; the fuse line is red like an exceeded limit. */
    C_L1=0xF08A5D, C_L2=0xE77FB3, C_L3=0xB8D86B, C_FUSE=0xE5534B
};
static const uint32_t phase_colors[ENERGY_PHASES]={C_L1,C_L2,C_L3};
enum { HOUSE_LABEL_W=100 };
enum {
    HEADER_H=HMI_VIEW_HEADER_HEIGHT, BODY_W=800, BODY_H=480-HEADER_H,
    CARD_TOP=51, CARD_H=240, ROWS=12, ROW_H=35,
    CHART_TOP=CARD_TOP+CARD_H+7, CHART_H=144, LEGEND_Y=CHART_TOP+19,
    FOOT_TOP=CHART_TOP+CHART_H+6, FOOT_H=480-FOOT_TOP, FOOT_TEXT=FOOT_TOP+21
};
/* Plot area of the 24-hour chart. */
enum { PLOT_L=52, PLOT_R=772, PLOT_T=CHART_TOP+48, PLOT_B=FOOT_TOP-20 };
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
static lv_obj_t *pv_value,*pv_caption,*pv_state,*grid_value,*grid_caption,*grid_state;
static lv_obj_t *legend_pv,*legend_grid,*legend_house;
static lv_obj_t *bat_value,*bat_caption,*bat_state,*bat_soc;
static lv_obj_t *house_value,*house_caption,*house_state,*scale[4];
static lv_obj_t *chart_title,*axis[5],*chart_unit,*fuse_tag;
static lv_obj_t *foot_pv,*foot_house,*foot_tariff;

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

/* Filled arrowhead with its tip on `tip`, pointing along (dx,dy). */
static void arrow(lv_layer_t *l,pt_t tip,int dx,int dy,uint32_t color)
{
    const int32_t len=13,half=8,x=origin.x1+tip.x,y=origin.y1+tip.y;
    const int32_t tip_y=y-dy*hmi_panel_height(len),wing=dx*hmi_panel_height(half);
    if(!visible(l,energy_triangle_box(x,y,x-dx*len-dy*half,tip_y-wing,x-dx*len+dy*half,tip_y+wing)))return;
    lv_draw_triangle_dsc_t d;
    lv_draw_triangle_dsc_init(&d);
    d.color=lv_color_hex(color);
    d.opa=LV_OPA_COVER;
    d.p[0].x=x; d.p[0].y=y;
    d.p[1].x=x-dx*len-dy*half; d.p[1].y=tip_y-wing;
    d.p[2].x=x-dx*len+dy*half; d.p[2].y=tip_y+wing;
    lv_draw_triangle(l,&d);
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

/* Ring colour for a source status: the accent colour only when online. */
static uint32_t status_color(uint8_t status,uint32_t accent)
{
    switch(status){
    case ENERGY_SOURCE_ONLINE:return accent;
    case ENERGY_SOURCE_OFFLINE:return C_OFFLINE;
    case ENERGY_SOURCE_INVALID:return C_INVALID;
    default:return C_RIM;
    }
}

/* Caption text: amber/red for offline/invalid, otherwise muted but legible. */
static uint32_t status_text_color(uint8_t status)
{
    return status==ENERGY_SOURCE_OFFLINE||status==ENERGY_SOURCE_INVALID?
           status_color(status,C_MUTED):C_MUTED;
}

/* Node disc with a ring that shows the source status; a dashed ring means
 * configured but no data has ever arrived. */
static void status_ring(lv_layer_t *l,pt_t c,int32_t r,int32_t width,uint8_t status,
                        uint32_t accent)
{
    if(status!=ENERGY_SOURCE_NO_DATA){
        circle(l,c,r,C_NODE,status_color(status,accent),width);
        return;
    }
    circle(l,c,r,C_NODE,C_NODE,0);
    for(int32_t a=0;a<360;a+=20)arc(l,c,r+1,width,a,a+11,C_DASH);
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

/* ---- node icons (offsets from the artwork, relative to node centre) ----- */

static pt_t at(pt_t c,int32_t dx,int32_t dy){ return (pt_t){c.x+dx,c.y+dy}; }

static void solar_icon(lv_layer_t *l,pt_t c,uint32_t color)
{
    arc(l,at(c,0,-25),8,2,0,360,color);
    line(l,at(c,0,-36),at(c,0,-40),color,2);
    line(l,at(c,-11,-25),at(c,-15,-25),color,2);
    line(l,at(c,11,-25),at(c,15,-25),color,2);
    const pt_t panel[]={at(c,-12,-11),at(c,12,-11),at(c,18,1),at(c,-18,1),at(c,-12,-11)};
    polyline(l,panel,5,color,2);
    line(l,at(c,-5,-11),at(c,-7,1),color,2);
    line(l,at(c,5,-11),at(c,7,1),color,2);
    line(l,at(c,-14,-5),at(c,15,-5),color,2);
}

static void grid_icon(lv_layer_t *l,pt_t c,uint32_t color)
{
    const pt_t tower[]={at(c,-14,-7),at(c,0,-40),at(c,14,-7)};
    polyline(l,tower,3,color,2);
    line(l,at(c,-10,-19),at(c,10,-19),color,2);
    line(l,at(c,-15,-31),at(c,15,-31),color,2);
    line(l,at(c,-12,-12),at(c,12,-12),color,2);
    line(l,at(c,0,-40),at(c,0,-7),color,2);
}

static void battery_icon(lv_layer_t *l,pt_t c,uint32_t color,int soc)
{
    rect(l,c.x-27,c.y-28,26,14,2,C_NODE,LV_OPA_TRANSP,color,2);
    rect(l,c.x,c.y-24,3,6,0,color,LV_OPA_COVER,color,0);
    if(soc>0)rect(l,c.x-24,c.y-25,(int32_t)((20*soc+50)/100),8,0,color,LV_OPA_COVER,color,0);
}

static void house_icon(lv_layer_t *l,pt_t c,uint32_t color)
{
    const pt_t roof[]={at(c,-18,-15),at(c,0,-32),at(c,18,-15)};
    const pt_t walls[]={at(c,-13,-19),at(c,-13,0),at(c,13,0),at(c,13,-19)};
    const pt_t door[]={at(c,-4,0),at(c,-4,-11),at(c,4,-11),at(c,4,0)};
    polyline(l,roof,3,color,3);
    polyline(l,walls,4,color,3);
    polyline(l,door,4,color,3);
}

/* ---- flow diagram ------------------------------------------------------- */

enum { FLOW_TOP=113, FLOW_MID=169, FLOW_BOTTOM=228 };
static const pt_t PV_C={82,FLOW_TOP},GRID_C={82,FLOW_BOTTOM},BAT_C={342,FLOW_TOP};
/* Without the solar plant, the grid node moves to the junction row. */
static const pt_t GRID_SOLO_C={82,FLOW_MID};
static const pt_t HOUSE_BAT_C={342,FLOW_BOTTOM},HOUSE_C={332,FLOW_MID},JUNCTION={224,FLOW_MID};

/* Links of the flow diagram (design coordinates). Pulses run along them. */
static const pt_t PV_PATH[]={{125,FLOW_TOP},{180,FLOW_TOP},{180,FLOW_MID},{224,FLOW_MID}};
static const pt_t GRID_PATH[]={{125,FLOW_BOTTOM},{180,FLOW_BOTTOM},{180,FLOW_MID},{224,FLOW_MID}};
/* Grid as the only source: a direct link to the house. */
static const pt_t GRID_DIRECT[]={{125,FLOW_MID},{275,FLOW_MID}};
/* Solar hidden, battery shown: a straight grid link to the bus. */
static const pt_t GRID_TO_BUS[]={{125,FLOW_MID},{224,FLOW_MID}};
static const pt_t BAT_PATH[]={{299,FLOW_TOP},{224,FLOW_TOP},{224,FLOW_MID}};
static const pt_t LOAD_BAT[]={{290,FLOW_BOTTOM},{224,FLOW_BOTTOM},{224,FLOW_MID}};
static const pt_t LOAD_SOLAR[]={{275,FLOW_MID},{224,FLOW_MID}};
#define PATH(p,link,offset) {p,sizeof p/sizeof *p,s->flows.link,s->spacing_##link,offset}
typedef struct { const pt_t *p; size_t n; energy_flow_t flow; uint32_t spacing,offset; } path_t;

/* The links that carry pulses for the topology in `s`, as draw_flow draws them. */
static size_t pulse_paths(const draw_state_t *s,path_t out[4])
{
    size_t n=0;
    if(s->solar){
        if(s->spacing_pv)out[n++]=(path_t)PATH(PV_PATH,pv,0);
        if(s->spacing_grid)out[n++]=(path_t)PATH(GRID_PATH,grid,28);
    }else if(s->spacing_grid){
        out[n++]=s->battery?(path_t)PATH(GRID_TO_BUS,grid,28):(path_t)PATH(GRID_DIRECT,grid,28);
    }
    if(s->battery){
        if(s->spacing_battery)out[n++]=(path_t)PATH(BAT_PATH,battery,56);
        if(s->spacing_house)out[n++]=(path_t)PATH(LOAD_BAT,house,12);
    }else if(s->solar&&s->spacing_house){
        out[n++]=(path_t)PATH(LOAD_SOLAR,house,12);
    }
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

/* Pulse dots have a 4 px radius and a 1 px border; keep a margin for anti-aliasing. */

static void invalidate_pulses(const draw_state_t *s)
{
    path_t paths[4];
    const size_t count=pulse_paths(s,paths);
    for(size_t i=0;i<count;i++)
        for(size_t j=1;j<paths[i].n;j++){
            const pt_t a=paths[i].p[j-1],b=paths[i].p[j];
            invalidate_design((a.x<b.x?a.x:b.x)-PULSE_PAD,(a.y<b.y?a.y:b.y)-PULSE_PAD,
                              (a.x>b.x?a.x:b.x)+PULSE_PAD,(a.y>b.y?a.y:b.y)+PULSE_PAD);
        }
}

static uint32_t flow_color(energy_flow_t f,uint32_t color)
{
    return f==ENERGY_FLOW_IDLE?C_RIM:color;
}

/* A train of pulses at constant speed; `spacing` px apart (0: none). */
static void pulse(lv_layer_t *l,const pt_t *path,size_t count,energy_flow_t flow,
                  uint32_t color,uint32_t phase,uint32_t spacing)
{
    const uint32_t total=energy_flow_path_length(path,count);
    if(!spacing||!total)return;
    pt_t p;
    for(uint32_t d=phase%spacing;d<total;d+=spacing)
        if(energy_flow_pulse_point(path,count,flow,d,&p))circle(l,p,4,C_WHITE,color,1);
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

void energy_overview_animate(bool enable)
{
    if(!animation_timer)return;
    if(enable){
        lv_timer_resume(animation_timer);
    }else{
        lv_timer_pause(animation_timer);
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
        if(!energy_damage_add(&damage,a.p,a.n,a.flow,a.spacing,painted_phase+a.offset)||
           !energy_damage_add(&damage,a.p,a.n,a.flow,a.spacing,next+a.offset))return false;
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
    if(!energy_overview_on_screen()||!flow_active(state.flows))return;
    const uint32_t before=flow_phase.phase;
    const uint32_t next=energy_flow_phase_advance(&flow_phase,lv_tick_get());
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

static void paint_solar(lv_layer_t *l,pt_t c)
{
    status_ring(l,c,44,3,state.status_pv,C_PV);
    solar_icon(l,c,state.valid_pv?C_PV:C_MUTED);
}
static void paint_grid(lv_layer_t *l,pt_t c)
{
    status_ring(l,c,44,3,state.status_grid,C_GRID);
    grid_icon(l,c,state.valid_grid?C_GRID:C_MUTED);
}
static void paint_battery(lv_layer_t *l,pt_t c)
{
    status_ring(l,c,44,3,state.status_battery,C_BATTERY);
    battery_icon(l,c,state.valid_battery?C_BATTERY:C_MUTED,state.soc);
}

static void paint_house(lv_layer_t *l,pt_t house)
{
    const int32_t ring=state.battery?47:59;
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
    house_icon(l,house,state.valid_house?C_ICON:C_MUTED);
}

static void draw_flow(lv_layer_t *l)
{
    const energy_flows_t f=state.flows;
    const uint32_t phase=flow_phase.phase;
    flow_drawn=true;
    GUI_PERF_PHASE(phase);
    if(state.solar){
        const pt_t *pv=PV_PATH,*grid=GRID_PATH;
        /* The common bus exists even when Solar is unbound. */
        const uint32_t bus_color=f.pv!=ENERGY_FLOW_IDLE&&f.grid==ENERGY_FLOW_IDLE?C_PV:
                                 f.grid!=ENERGY_FLOW_IDLE&&f.pv==ENERGY_FLOW_IDLE?C_GRID:C_RIM;
        line(l,pv[2],pv[3],bus_color,3);
        /* The configured topology is static, even if its bindings are absent. */
        polyline(l,pv,3,flow_color(f.pv,C_PV),3);
        if(f.pv==ENERGY_FLOW_TO_BUS)arrow(l,pv[3],1,0,C_PV);
        pulse(l,pv,4,f.pv,C_PV,phase,state.spacing_pv);
        draw_node(l,PV_C,45,paint_solar);
        polyline(l,grid,3,flow_color(f.grid,C_GRID),3);
        if(f.grid==ENERGY_FLOW_FROM_BUS)arrow(l,grid[0],-1,0,C_GRID);
        if(f.grid==ENERGY_FLOW_TO_BUS)arrow(l,grid[2],0,-1,C_GRID);
        pulse(l,grid,4,f.grid,C_GRID,phase+28u,state.spacing_grid);
    }else if(!state.battery){
        /* Grid is the only source: one direct link to the house, one arrow, no junction. */
        const pt_t *grid=GRID_DIRECT;
        polyline(l,grid,2,flow_color(f.grid,C_GRID),3);
        if(f.grid==ENERGY_FLOW_FROM_BUS)arrow(l,grid[0],-1,0,C_GRID);
        if(f.grid==ENERGY_FLOW_TO_BUS)arrow(l,grid[1],1,0,C_GRID);
        pulse(l,grid,2,f.grid,C_GRID,phase+28u,state.spacing_grid);
    }else{
        /* Solar plant hidden in Energy settings: a straight grid link. */
        const pt_t *grid=GRID_TO_BUS;
        polyline(l,grid,2,flow_color(f.grid,C_GRID),3);
        if(f.grid==ENERGY_FLOW_FROM_BUS)arrow(l,grid[0],-1,0,C_GRID);
        if(f.grid==ENERGY_FLOW_TO_BUS)arrow(l,grid[1],1,0,C_GRID);
        pulse(l,grid,2,f.grid,C_GRID,phase+28u,state.spacing_grid);
    }
    const pt_t grid_c=state.solar?GRID_C:GRID_SOLO_C;
    draw_node(l,grid_c,45,paint_grid);
    pt_t house=HOUSE_C;
    int32_t ring=59;
    if(state.battery){
        const pt_t *bat=BAT_PATH,*load=LOAD_BAT;
        polyline(l,bat,3,flow_color(f.battery,C_BATTERY),3);
        polyline(l,load,3,flow_color(f.house,C_HOUSE),3);
        if(f.battery==ENERGY_FLOW_FROM_BUS)arrow(l,bat[0],1,0,C_BATTERY);
        if(f.battery==ENERGY_FLOW_TO_BUS)arrow(l,bat[2],0,1,C_BATTERY);
        if(f.house==ENERGY_FLOW_FROM_BUS)arrow(l,load[0],1,0,C_HOUSE);
        pulse(l,bat,3,f.battery,C_BATTERY,phase+56u,state.spacing_battery);
        pulse(l,load,3,f.house,C_HOUSE,phase+12u,state.spacing_house);
        house=HOUSE_BAT_C;
        ring=47;
    }else if(state.solar){
        const pt_t *load=LOAD_SOLAR;
        polyline(l,load,2,flow_color(f.house,C_HOUSE),3);
        if(f.house==ENERGY_FLOW_FROM_BUS)arrow(l,load[0],1,0,C_HOUSE);
        pulse(l,load,2,f.house,C_HOUSE,phase+12u,state.spacing_house);
    }
    /* A junction only where flows merge or split. */
    if(state.solar||state.battery)
        circle(l,JUNCTION,5,flow_active(f)?C_JUNCTION:C_RIM,C_RIM,0);
    if(state.battery){
        draw_node(l,BAT_C,45,paint_battery);
    }
    draw_node(l,house,ring+5,paint_house);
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

static int32_t series_y(size_t which,double value)
{
    return which<3?energy_chart_y(value,state.step,PLOT_T,PLOT_B-PLOT_T):
                   energy_current_y(value,state.amp_step,PLOT_T,PLOT_B-PLOT_T);
}

static EXT_RAM_BSS_ATTR energy_overlay_t overlay;
static EXT_RAM_BSS_ATTR energy_events_t displayed,details;
static uint32_t chart_now,chart_span;
static unsigned chart_sources;
static bool chart_utc;
static lv_obj_t *markers[EVENT_MARKS],*popup,*info;
static size_t detail_index;
static uint32_t detail_now;
static bool detail_utc;

static uint32_t event_color(unsigned status)
{
    return status==ENERGY_DISPLAY_STALE?C_OFFLINE:C_INVALID;
}

static void draw_events(lv_layer_t *l)
{
    for(int x=0;x<=EVENT_WIDTH;){
        int end=x+1;
        while(end<=EVENT_WIDTH&&overlay.shade[end]==overlay.shade[x])end++;
        if(overlay.shade[x])rect(l,PLOT_L+x,PLOT_T,end-x,PLOT_B-PLOT_T,0,
                                 event_color(overlay.shade[x]),LV_OPA_10,0,0);
        x=end;
    }
    for(size_t i=0;i<overlay.count;i++){
        const energy_mark_t m=overlay.marks[i];
        const int x=PLOT_L+m.x;
        for(int y=PLOT_T;y<PLOT_B;y+=8)
            line(l,(pt_t){x,y},(pt_t){x,y+3},m.recovery?C_GRID:event_color(m.status),1);
    }
}

/* Clip the affected series only. Keep the averages on both sides of the gap. */
static void event_segment(lv_layer_t *l,pt_t a,pt_t b,unsigned source,uint32_t color)
{
    for(int x=a.x;x<=b.x;){
        if(overlay.mask[x-PLOT_L]&(1u<<source)){x++;continue;}
        int last=x;
        while(last<b.x&&!(overlay.mask[last+1-PLOT_L]&(1u<<source)))last++;
        const int dx=b.x-a.x,dy=b.y-a.y;
        if(last>x)line(l,(pt_t){x,a.y+(x-a.x)*dy/dx},(pt_t){last,a.y+(last-a.x)*dy/dx},color,2);
        x=last+1;
    }
}

static void draw_series(lv_layer_t *l,size_t which,uint32_t color)
{
    size_t run=0;                       /* valid points in the current segment */
    pt_t previous={0,0};
    const size_t points=state.history_points;
    for(size_t i=0;i<=points;i++){
        const energy_display_reading_t r=series_value(i<points?&state.history[i]:NULL,which);
        if(!energy_display_valid(r)){
            /* A lone point (e.g. the first minutes after boot) is a dot, not nothing. */
            if(run==1&&!(overlay.mask[previous.x-PLOT_L]&(1u<<which)))circle(l,previous,3,color,color,0);
            run=0;
            continue;
        }
        const pt_t p={energy_chart_x(i,points,PLOT_L,PLOT_R-PLOT_L),series_y(which,r.watts)};
        if(run)event_segment(l,previous,p,which,color);
        previous=p;
        run++;
    }
}

/* Current chart: zero at the bottom, the fuse as a dashed red line. */
static void draw_current_chart(lv_layer_t *l)
{
    const int32_t legend[]={345,479,628};
    for(size_t j=0;j<ENERGY_PHASES;j++)
        line(l,(pt_t){legend[j],LEGEND_Y},(pt_t){legend[j]+24,LEGEND_Y},phase_colors[j],3);
    for(int32_t x=PLOT_L;x<=PLOT_R;x+=(PLOT_R-PLOT_L)/4)
        line(l,(pt_t){x,PLOT_T},(pt_t){x,PLOT_B},C_RIM,1);
    for(int32_t k=0;k<4;k++){
        const int32_t y=PLOT_T+k*(PLOT_B-PLOT_T)/3;
        line(l,(pt_t){PLOT_L,y},(pt_t){PLOT_R,y},k==3?C_ZERO:C_RIM,1);
    }
    const int32_t fuse_y=energy_current_y((double)state.fuse_a,state.amp_step,PLOT_T,PLOT_B-PLOT_T);
    for(int32_t x=PLOT_L;x<PLOT_R;x+=10){
        const int32_t end=x+6<PLOT_R?x+6:PLOT_R;
        rect(l,x,fuse_y,end-x,1,0,C_FUSE,LV_OPA_COVER,C_FUSE,0);
    }
    for(size_t j=0;j<ENERGY_PHASES;j++)draw_series(l,3+j,phase_colors[j]);
}

static void draw_chart(lv_layer_t *l)
{
    GUI_PERF_COUNT(GUI_PERF_CHART_BUILDS);
    if(state.unit==ENERGY_UNIT_A){
        draw_current_chart(l);
        return;
    }
    if(state.solar)line(l,(pt_t){345,LEGEND_Y},(pt_t){369,LEGEND_Y},state.valid_pv?C_PV:C_MUTED,3);
    line(l,(pt_t){479,LEGEND_Y},(pt_t){503,LEGEND_Y},state.valid_house?C_HOUSE:C_MUTED,3);
    line(l,(pt_t){628,LEGEND_Y},(pt_t){652,LEGEND_Y},state.valid_grid?C_GRID:C_MUTED,3);
    for(int32_t x=PLOT_L;x<=PLOT_R;x+=(PLOT_R-PLOT_L)/4)
        line(l,(pt_t){x,PLOT_T},(pt_t){x,PLOT_B},C_RIM,1);
    for(int32_t k=0;k<4;k++){
        const int32_t y=PLOT_T+k*(PLOT_B-PLOT_T)/3;
        line(l,(pt_t){PLOT_L,y},(pt_t){PLOT_R,y},k==2?C_ZERO:C_RIM,1);
    }
    if(bound_pv&&state.solar)draw_series(l,0,C_PV);
    if(bound_house)draw_series(l,1,C_HOUSE);
    if(bound_grid)draw_series(l,2,C_GRID);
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
        rect(l,10,CARD_TOP,421,CARD_H,6,C_CARD,LV_OPA_COVER,C_RIM,1);
        draw_flow(l);
    }
    if(drawn(l,441,CARD_TOP,349,CARD_H)){
        rect(l,441,CARD_TOP,349,CARD_H,6,C_CARD,LV_OPA_COVER,C_RIM,1);
        if(state.unit==ENERGY_UNIT_A)rect(l,455,216,322,1,0,C_RIM,LV_OPA_COVER,C_RIM,0);
    }
    if(drawn(l,10,CHART_TOP,780,CHART_H)){
        rect(l,10,CHART_TOP,780,CHART_H,6,C_CARD,LV_OPA_COVER,C_RIM,1);
        draw_chart(l);
        draw_events(l);
    }
    if(drawn(l,0,FOOT_TOP,BODY_W,FOOT_H))rect(l,0,FOOT_TOP,BODY_W,FOOT_H,0,C_HEADER,LV_OPA_COVER,C_HEADER,0);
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

/* Centre on x with a known width: lv_obj_get_width() is 0 until the first
 * layout pass, so it cannot be used during creation or the first render. */
static void move_text(lv_obj_t *t,int32_t x,int32_t baseline,int32_t width)
{
    const lv_font_t *font=lv_obj_get_style_text_font(t,0);
    const int32_t ascent=lv_font_get_line_height(font)-font->base_line;
    set_pos(t,x-width/2,baseline-ascent-HEADER_H);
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

static void render_node(lv_obj_t *value, lv_obj_t *status, const char *name,
                        energy_display_reading_t reading, energy_flow_t flow, bool grid,
                        uint32_t color, const lv_font_t *font)
{
    char text[40];
    energy_format_node_power(text, sizeof text, reading, grid);
    fit_node_power(value, text, font);
    set_text(value, text, energy_display_valid(reading) ? color : C_MUTED);

    energy_format_caption(text, sizeof text, name, reading, flow, grid);
    const char *suffix = strstr(text, ENERGY_BULLET);
    set_text(status, suffix ? suffix + sizeof(ENERGY_BULLET) - 1 : "",
             energy_display_valid(reading)?C_CAPTION:C_MUTED);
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

static void render_events(const energy_display_data_t *d)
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
    if(!memcmp(&next,&overlay,sizeof next))return;
    overlay=next;
    invalidate_design(PLOT_L-2,PLOT_T-2,PLOT_R+2,PLOT_B+2);
    for(size_t i=0;i<EVENT_MARKS;i++){
        show(markers[i],i<overlay.count);
        if(i>=overlay.count)continue;
        const energy_mark_t m=overlay.marks[i];
        const bool stale=m.status==ENERGY_DISPLAY_STALE;
        set_text(markers[i],m.recovery?(stale?"ONLINE":"VALID"):(stale?"OFFLINE":"INVALID"),
                 m.recovery?C_GRID:event_color(m.status));
        set_pos(markers[i],PLOT_L+m.x+(m.x>EVENT_WIDTH-18?-16:4),PLOT_B-HEADER_H-2);
    }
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
    int x=p.x-area.x1-PLOT_L,best=21,anchor=-1;
    for(size_t i=0;i<overlay.count;i++){
        int dx=abs(x-overlay.marks[i].x);
        if(dx<best){best=dx;anchor=overlay.marks[i].x;}
    }
    details.count=0;
    for(size_t i=0;i<displayed.count;i++){
        const energy_event_t r=displayed.rows[i];
        if(!(chart_sources&(1u<<r.source)))continue;
        const int a=energy_event_x(r.start,chart_now,chart_span);
        const int b=energy_event_x(r.end?r.end:chart_now,chart_now,chart_span);
        if((anchor>=0&&((a>=0&&abs(a-anchor)<EVENT_GROUP)||
           (b>=0&&r.recovered&&abs(b-anchor)<EVENT_GROUP)))||(x>=a&&x<=b))
            energy_events_append(&details,r);
    }
    if(!details.count)return;
    detail_index=0;
    detail_now=chart_now;
    detail_utc=chart_utc;
    show_detail();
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
    const int32_t kw=n->step/1000,a=n->amp_step;
    char s[16];
    const int32_t values[]={2*kw,kw,0,-kw},currents[]={3*a,2*a,a,0};
    for(size_t i=0;i<4;i++){
        (void)snprintf(s,sizeof s,"%ld",(long)(amps?currents[i]:values[i]));
        set_text(scale[i],s,C_AXIS);
    }
    set_text(chart_unit,amps?"A":"kW",C_UNIT);
    /* In A the legend names the phases; Solar's slot is L1 even without PV. */
    set_text(legend_pv,amps?"L1":"Solar",amps||n->valid_pv?C_CAPTION:C_MUTED);
    set_text(legend_house,amps?"L2":"House",amps||n->valid_house?C_CAPTION:C_MUTED);
    set_text(legend_grid,amps?"L3":"Grid",amps||n->valid_grid?C_CAPTION:C_MUTED);
    show(legend_pv,amps||n->solar);
    show(fuse_tag,amps);
    if(amps){
        (void)snprintf(s,sizeof s,"FUSE %u A",(unsigned)n->fuse_a);
        set_text(fuse_tag,s,C_FUSE);
        const int32_t y=energy_current_y((double)n->fuse_a,a,PLOT_T,PLOT_B-PLOT_T);
        /* Above the line, or below it when the fuse is at the top of the chart. */
        place_text(fuse_tag,PLOT_R-2,y-3<PLOT_T+10?y+11:y-3,120);
    }
}

/* Topology changes take the full fallback. With fixed topology a path has
 * identical bounds in both directions, including endpoints, arrows and bus. */
static void invalidate_link(const pt_t *points,size_t count)
{
    for(size_t i=1;i<count;i++){
        const pt_t a=points[i-1],b=points[i];
        const energy_box_t box=energy_box_pad(a.x,a.y,b.x,b.y,15);
        invalidate_design(box.x1,box.y1,box.x2,box.y2);
    }
}

static void invalidate_node(pt_t c)
{
    const int32_t ry=hmi_panel_height(47)+1;
    invalidate_design(c.x-47,c.y-ry,c.x+47,c.y+ry);
}

static void invalidate_changes(const draw_state_t *old,const draw_state_t *now)
{
    const energy_state_diff_t diff=state_valid?energy_draw_state_diff(old,now):
        (energy_state_diff_t){.mask=ENERGY_DIFF_FULL};
    if(!diff.mask)return;
    if(diff.mask&ENERGY_DIFF_FULL){
        GUI_PERF_FULL((uint32_t)lv_obj_get_width(body)*(uint32_t)lv_obj_get_height(body));
        lv_obj_invalidate(body);
        return;
    }
    if((diff.mask&ENERGY_DIFF_PV)&&now->solar)invalidate_node(PV_C);
    if(diff.mask&ENERGY_DIFF_GRID)invalidate_node(now->solar?GRID_C:GRID_SOLO_C);
    if((diff.mask&ENERGY_DIFF_BATTERY)&&now->battery)invalidate_node(BAT_C);
    if((diff.mask&ENERGY_DIFF_PV_PATH)&&now->solar)invalidate_link(PV_PATH,4);
    if(diff.mask&ENERGY_DIFF_GRID_PATH){
        if(now->solar)invalidate_link(GRID_PATH,4);
        else invalidate_link(now->battery?GRID_TO_BUS:GRID_DIRECT,2);
    }
    if((diff.mask&ENERGY_DIFF_BATTERY_PATH)&&now->battery)invalidate_link(BAT_PATH,3);
    if(diff.mask&ENERGY_DIFF_LOAD_PATH){
        if(now->battery)invalidate_link(LOAD_BAT,3);
        else if(now->solar)invalidate_link(LOAD_SOLAR,2);
    }
    if(flow_active(old->flows)!=flow_active(now->flows)&&(now->solar||now->battery))
        invalidate_design(JUNCTION.x-7,JUNCTION.y-7,JUNCTION.x+7,JUNCTION.y+7);
    /* Consumer rows are LVGL children. Their labels, visibility, color and
     * dimensions already invalidate the changed and removed rows. */
    if(diff.mask&ENERGY_DIFF_CARD)invalidate_design(441,CARD_TOP,789,CARD_TOP+CARD_H-1);
    if((diff.mask&ENERGY_DIFF_LEGEND)&&!(diff.mask&ENERGY_DIFF_CHART_ALL))
        invalidate_design(340,LEGEND_Y-6,658,LEGEND_Y+6);
    if(diff.mask&ENERGY_DIFF_PULSES){
        invalidate_pulses(old);
        invalidate_pulses(now);
    }
    if(diff.mask&ENERGY_DIFF_RING){
        const pt_t c=now->battery?HOUSE_BAT_C:HOUSE_C;
        const int32_t r=(now->battery?47:59)+5+2;
        const int32_t ry=hmi_panel_height(r)+1;
        invalidate_design(c.x-r,c.y-ry,c.x+r,c.y+ry);
    }
    /* Chart card interior; series may be drawn past the plot edges by their width. */
    enum { CHART_Y1=CHART_TOP+2, CHART_Y2=PLOT_B+8, CHART_X2=PLOT_R+6 };
    if(diff.mask&ENERGY_DIFF_CHART_ALL){
        invalidate_design(10,CHART_Y1,789,CHART_Y2);
    }else if(diff.mask&ENERGY_DIFF_CHART_TAIL){
        /* The segment into the first changed point changes too. */
        const size_t from=diff.first_point?diff.first_point-1:0;
        invalidate_design(energy_chart_x(from,now->history_points,PLOT_L,PLOT_R-PLOT_L)-6,
                          CHART_Y1,CHART_X2,CHART_Y2);
    }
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
    n.flows=energy_flows(d);
    n.valid_pv=energy_display_valid(d->pv);
    n.valid_grid=energy_display_valid(d->grid);
    n.valid_battery=energy_display_valid(d->battery);
    n.valid_house=energy_display_valid(d->house);
    n.status_pv=(uint8_t)energy_source_status(bound_pv,d->pv);
    n.status_grid=(uint8_t)energy_source_status(bound_grid,d->grid);
    n.status_house=(uint8_t)energy_source_status(bound_house,d->house);
    n.status_battery=(uint8_t)energy_source_status(n.battery,d->battery);
    n.spacing_pv=n.flows.pv?energy_pulse_spacing(d->pv.watts,grid_limit_w):0;
    n.spacing_grid=n.flows.grid?energy_pulse_spacing(d->grid.watts,grid_limit_w):0;
    n.spacing_battery=n.flows.battery?energy_pulse_spacing(d->battery.watts,grid_limit_w):0;
    n.spacing_house=n.flows.house?energy_pulse_spacing(d->house.watts,grid_limit_w):0;
    show(no_flow_data,!energy_any_power_available(d));
    set_text(pv_caption,"SOLAR",n.valid_pv?C_CAPTION:C_MUTED);
    set_text(grid_caption,"GRID",n.valid_grid?C_CAPTION:C_MUTED);
    set_text(house_caption,"HOUSE",n.valid_house?C_CAPTION:C_MUTED);
    set_text(bat_caption,"BATTERY",n.valid_battery?C_CAPTION:C_MUTED);
    n.soc=energy_battery_soc(d);

    render_node(pv_value,pv_state,"SOLAR",d->pv,n.flows.pv,false,C_PV,&hmi_roboto_14);
    render_node(grid_value,grid_state,"GRID",d->grid,n.flows.grid,true,C_GRID,&hmi_roboto_14);
    render_node(house_value,house_state,"HOUSE",d->house,ENERGY_FLOW_IDLE,false,C_WHITE,
                &hmi_roboto_18);
    /* Not online: the caption names the source status in its ring colour. */
    lv_obj_t *const status_labels[]={pv_state,grid_state,house_state};
    const uint8_t statuses[]={n.status_pv,n.status_grid,n.status_house};
    for(size_t i=0;i<3;i++)
        if(statuses[i]!=ENERGY_SOURCE_ONLINE)
            set_text(status_labels[i],energy_source_word((energy_source_status_t)statuses[i]),
                     status_text_color(statuses[i]));
    lv_obj_t *const solar_labels[]={pv_value,pv_caption,pv_state,legend_pv,foot_pv};
    for(size_t i=0;i<sizeof solar_labels/sizeof *solar_labels;i++)show(solar_labels[i],n.solar);
    const pt_t grid_c=n.solar?GRID_C:GRID_SOLO_C;
    move_text(grid_value,grid_c.x,grid_c.y+13,76);
    move_text(grid_caption,grid_c.x,grid_c.y+24,58);
    move_text(grid_state,grid_c.x,grid_c.y+33,52);
    const pt_t house=n.battery?HOUSE_BAT_C:HOUSE_C;
    move_text(house_value,house.x,house.y+22,HOUSE_LABEL_W);
    move_text(house_caption,house.x,house.y+32,HOUSE_LABEL_W);
    move_text(house_state,house.x,house.y+41,HOUSE_LABEL_W);

    char s[48];
    lv_obj_t *const battery_labels[]={bat_value,bat_caption,bat_state,bat_soc};
    for(size_t i=0;i<4;i++)show(battery_labels[i],n.battery);
    if(n.battery){
        energy_format_node_power(s,sizeof s,d->battery,true);
        fit_node_power(bat_value,s,&hmi_roboto_14);
        set_text(bat_value,s,n.valid_battery?C_BATTERY:C_MUTED);
        set_text(bat_state,energy_battery_state(d),n.valid_battery?C_BATTERY:
                 status_text_color(n.status_battery));
        if(n.soc>=0)(void)snprintf(s,sizeof s,"%d%%",n.soc);
        else (void)snprintf(s,sizeof s,"--%%");
        set_text(bat_soc,s,n.soc>=0?C_WHITE:C_MUTED);
    }

    render_ring(d,&n);
    const bool amps=unit_mode==ENERGY_UNIT_A;
    set_text(card_title,amps?"PHASES":"CONSUMERS",C_TEXT);
    show(list,!amps);
    show(phase_panel,amps);
    render_consumers(d);
    render_phases(d);

    energy_footer_text_t footer;
    energy_format_footer(&footer,d);
    set_text(foot_pv,footer.pv,energy_quantity_valid(d->pv_today)?C_PV:C_MUTED);
    set_text(foot_house,footer.house,energy_quantity_valid(d->house_today)?C_HOUSE:C_MUTED);
    render_history(d,&n);
    render_events(d);
    set_text(foot_tariff,footer.tariff,C_FOOTER);
    show(sim_label,d->simulated);

    invalidate_changes(&state,&n);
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

    /* Flow nodes: value and caption under the icon. */
    pv_value=text(body,"-- kW",C_MUTED,f14,PV_C.x,PV_C.y+13,mid,76);
    pv_caption=text(body,"SOLAR",C_CAPTION,f8,PV_C.x,PV_C.y+24,mid,58);
    pv_state=text(body,"",C_CAPTION,f8,PV_C.x,PV_C.y+33,mid,52);
    grid_value=text(body,"-- kW",C_MUTED,f14,GRID_C.x,GRID_C.y+13,mid,76);
    grid_caption=text(body,"GRID",C_CAPTION,f8,GRID_C.x,GRID_C.y+24,mid,58);
    grid_state=text(body,"",C_CAPTION,f8,GRID_C.x,GRID_C.y+33,mid,52);
    bat_soc=text(body,"--%",C_MUTED,f12,BAT_C.x+26,BAT_C.y-16,mid,44);
    bat_value=text(body,"-- kW",C_MUTED,f14,BAT_C.x,BAT_C.y+8,mid,76);
    bat_caption=text(body,"BATTERY",C_CAPTION,f10,BAT_C.x,BAT_C.y+25,mid,90);
    bat_state=text(body,"",C_MUTED,f8,BAT_C.x,BAT_C.y+36,mid,90);
    house_value=text(body,"-- kW",C_MUTED,f18,HOUSE_C.x,HOUSE_C.y+23,mid,HOUSE_LABEL_W);
    house_caption=text(body,"HOUSE",C_CAPTION,f8,HOUSE_C.x,HOUSE_C.y+32,mid,HOUSE_LABEL_W);
    house_state=text(body,"",C_CAPTION,f8,HOUSE_C.x,HOUSE_C.y+41,mid,HOUSE_LABEL_W);

    no_flow_data=text(body,"NO LIVE DATA",C_MUTED,f10,218,69,mid,112);

    /* Top-right card: consumers largest first in kW, phases against the fuse in A. */
    card_title=text(body,"CONSUMERS",C_TEXT,f16,455,75,left,200);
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
        r->value=text(r->row,"",C_TEXT,f14,335,17,right,100);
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
    chart_title=text(body,energy_span_title(ENERGY_SPAN_24H),C_TEXT,f18,23,CHART_TOP+24,left,220);
    legend_pv=text(body,"Solar",C_CAPTION,f12,376,LEGEND_Y+4,left,70);
    legend_house=text(body,"House",C_CAPTION,f12,510,LEGEND_Y+4,left,70);
    legend_grid=text(body,"Grid",C_CAPTION,f12,659,LEGEND_Y+4,left,70);
    chart_unit=text(body,"kW",C_UNIT,f10,23,PLOT_T-7,left,30);
    fuse_tag=text(body,"",C_FUSE,f8,PLOT_R-2,PLOT_T,right,120);
    show(fuse_tag,false);
    for(size_t i=0;i<4;i++)scale[i]=text(body,"",C_AXIS,f10,43,PLOT_T+4+(PLOT_B-PLOT_T)*(int32_t)i/3,right,40);
    for(size_t i=0;i<5;i++)
        axis[i]=text(body,energy_span_label(ENERGY_SPAN_24H,i),C_AXIS,f10,PLOT_L+180*(int32_t)i,PLOT_B+10,
                     i==0?left:i==4?right:mid,44);

    /* Footer day counters. */
    foot_pv=text(body,"",C_PV,f12,15,FOOT_TEXT,left,260);
    foot_house=text(body,"",C_HOUSE,f12,290,FOOT_TEXT,left,260);
    foot_tariff=text(body,"",C_FOOTER,f12,785,FOOT_TEXT,right,220);
    sim_label=text(body,"SIMULATION - NOT LIVE",C_WARN,f12,560,FOOT_TEXT,mid,170);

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

    memset(&overlay,0,sizeof overlay);
    for(size_t i=0;i<EVENT_MARKS;i++){
        lv_obj_t *label=text(body,"",C_TEXT,f10,0,0,mid,72);
        lv_obj_set_style_transform_pivot_x(label,0,0);
        lv_obj_set_style_transform_pivot_y(label,0,0);
        lv_obj_set_style_transform_rotation(label,2700,0);
        lv_obj_set_style_bg_color(label,lv_color_hex(C_CARD),0);
        lv_obj_set_style_bg_opa(label,LV_OPA_70,0);
        markers[i]=label;
        show(label,false);
    }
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

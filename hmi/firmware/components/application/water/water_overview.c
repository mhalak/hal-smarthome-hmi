#include "water_overview.h"
#include "hmi_popup.h"
#include "water_unit_font.h"
#include "product_ui.h"
#include "water_home.inc"
#include "sdkconfig.h"
#ifdef ESP_PLATFORM
#include "esp_log.h"
#endif
#include <stdio.h>
#include <string.h>

enum { BG=0x10171F,CARD=0x151E28,HEADER=0x202B37,BORDER=0x344251,
       TEXT=0xEDF3F7,MUTED=0xA9BCCB,BLUE=0x49BDE9,GREEN=0x65D2A7,
       YELLOW=0xEDC35B,ORANGE=0xFF9E47,RED=0xF07878 };
enum { REGULATOR, VALVE, METER, FILTER_1, FILTER_2, FILTER_3, SOFTENER, HOUSE, NODES };
#define WATER_STRING_INNER(v) #v
#define WATER_STRING(v) WATER_STRING_INNER(v)
#ifdef HMI_WATER_SETPOINT_BAR
#define SETTING_TEXT "SET " WATER_STRING(HMI_WATER_SETPOINT_BAR) " bar"
#define SETTING_DETAIL WATER_STRING(HMI_WATER_SETPOINT_BAR) " bar"
#else
#define SETTING_TEXT "MANUAL"
#define SETTING_DETAIL "--"
#endif
static const char *const names[NODES]={"Regulator","Valve","Meter","Filter 1","Filter 2","Filter 3","Softener","House"};
#ifndef HMI_WATER_FILTER_1
#define HMI_WATER_FILTER_1 NULL
#endif
#ifndef HMI_WATER_FILTER_2
#define HMI_WATER_FILTER_2 NULL
#endif
#ifndef HMI_WATER_FILTER_3
#define HMI_WATER_FILTER_3 NULL
#endif
static const char *const filter_labels[]={HMI_WATER_FILTER_1,HMI_WATER_FILTER_2,HMI_WATER_FILTER_3};
static lv_obj_t *filter_titles[3];
static char filter_types[3][16];

/* Model follows the current GMR snapshot. A local label is the fallback
 * for installations that do not publish cartridge metadata. */
static void set_filter_type(unsigned i,const char *model)
{
    const char *s=filter_labels[i];
    if(model && !strcmp(model,"PP50M20BB"))s="50 micron";
    else if(model && !strcmp(model,"PP5M20BB"))s="5 micron";
    else if(model && !strcmp(model,"BL20BB"))s="Carbon";
    if(!s)s="";
    size_t n=strlen(s);
    if(n>=sizeof filter_types[i])n=0;
    memcpy(filter_types[i],s,n);
    filter_types[i][n]='\0';
    if(n>7 && strcmp(s+n-7," micron")==0){
        /* Replace the seven-byte suffix with a shorter UTF-8 suffix, including NUL. */
        static const char suffix[]=" \xc2\xb5m";
        memcpy(filter_types[i]+n-7,suffix,sizeof suffix);
    }
    lv_label_set_text_fmt(filter_titles[i],"%s%s%s",names[FILTER_1+i],n?"\n":"",filter_types[i]);
}
static unsigned selected;
static const product_valve_port_t *valve_port;
static const product_regen_port_t *regen_port;
static product_regen_state_t regen_result;
static bool regen_failed;
static const product_service_port_t *service_port;
static product_service_log_t history_snapshot;
static product_regen_state_t service_result;
static bool service_failed;

void product_ui_bind_maintenance(const product_service_port_t *port)
{
    service_port=port;
    history_snapshot=(product_service_log_t){0};
}

void product_ui_bind_regeneration(const product_regen_port_t *port)
{
    regen_port=port;
}
static product_valve_state_t valve_result;
static bool water_held;
static bool water_live,submit_failed,show_result,can_stop,can_disarm;
static product_valve_command_t requested;
static gmr_protection_t protection;
static bool physical_ready,live_request,panel_request,manual_on;
static gmr_valve_gateway_t gateway;
static bool sensors_dry;
static lv_obj_t *hold_panel,*hold_button,*hold_hint,*hold_caption;
static bool holding,pulsing;
static void finish_hold(const char *reason);
static void end_hold(void);
static uint32_t hold_started,hold_last,hold_pulse,hold_progress;
/* Visual carry-over only. Each new press starts a fresh controller gesture. */
static uint32_t ring_origin;
static void poll_command(void);
void product_ui_bind_main_valve(const product_valve_port_t *port)
{
    valve_port=port;
    valve_result=PRODUCT_VALVE_OFFLINE;
    submit_failed=false;
}
static lv_obj_t *overview,*node_states[NODES],*node_titles[NODES];
static hmi_popup_t popup;
static gmr_softener_t softener;
static water_valve_t valve;
static gmr_relay_t relay_state;
static water_leak_state_t leak_state;
static lv_obj_t *metric[5],*leak_title,*leak_list,*filter_state[3],*filter_bar[3],*log_list;
static lv_obj_t *filter_id[3],*filter_volume[3],*filter_age[3],*filter_legend;
static lv_obj_t *filter_card[3],*filter_number[3];
static const int filter_widths[]={92,74,52};
/* One sheet shared by all three filters. The source snapshot expires after render. */
typedef struct {
    char model[24],price[20],date[16];
    char usage[2][56],remaining[2][24];
    water_reading_t ratio[2];
    bool estimate,missing_volume,partial_volume,simulated;
} filter_info_t;
static filter_info_t filter_info[3];
static void update_details(void);
static unsigned node_ids[NODES]={REGULATOR,VALVE,METER,FILTER_1,FILTER_2,FILTER_3,SOFTENER,HOUSE};

/* All coordinates are relative to the pipe centre at one touch target.
 * Only measured flow enables the moving highlights. */
enum { PIPE=0x538BA8, EDGE=0x91D8F5, STEEL=0x355D75, INK=0x122334,
       PIPELINE_HEIGHT=144 };
static lv_obj_t *pipeline;
static water_path_t path_state;
static lv_timer_t *flow_timer;
static unsigned phase;

static void move_water(lv_timer_t *timer)
{
    (void)timer;
    if(path_state!=WATER_FLOWING || !lv_obj_is_visible(pipeline) || hmi_popup_visible(&popup))return;
    phase=(lv_tick_get()/20)%48;
    lv_area_t a;
    lv_obj_get_coords(pipeline,&a);
    a.y1+=60;
    a.y2=a.y1+8;
    lv_obj_invalidate_area(pipeline,&a);
}

enum { VALVE_RED=0xFF626D, VALVE_GREEN=0x56E2A2 };

static uint32_t valve_color(void)
{
    return protection==GMR_PROTECTION_ARMED?VALVE_RED:
           protection!=GMR_PROTECTION_DISARMED?MUTED:can_stop && sensors_dry?VALVE_GREEN:YELLOW;
}

typedef struct {
    lv_layer_t *layer;
    int32_t x,y;
    bool muted;
} drawing_t;

static lv_color_t paint(drawing_t p,uint32_t rgb)
{
    if(!p.muted)return lv_color_hex(rgb);
    const uint8_t grey=(3*((rgb>>16)&255)+6*((rgb>>8)&255)+(rgb&255))/10;
    return lv_color_make(grey,grey,grey);
}

static void part(drawing_t p,int x,int y,int w,int h,int radius,uint32_t fill)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color=paint(p,fill);
    d.bg_opa=LV_OPA_COVER;
    d.radius=radius;
    lv_area_t a={p.x+x,p.y+y,p.x+x+w-1,p.y+y+h-1};
    lv_draw_rect(p.layer,&d,&a);
}

static void stroke(drawing_t p,int x,int y,int u,int v,int width,uint32_t rgb)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color=paint(p,rgb);
    d.width=width;
    d.round_start=d.round_end=1;
    d.p1.x=p.x+x; d.p1.y=p.y+y;
    d.p2.x=p.x+u; d.p2.y=p.y+v;
    lv_draw_line(p.layer,&d);
}

static void coupling(drawing_t p,int x)
{
    part(p,x-3,-10,7,21,2,STEEL);
    part(p,x-2,-9,4,18,1,EDGE);
    part(p,x-2,4,4,4,0,PIPE);
}

static void regulator_icon(drawing_t p)
{
    /* Knurled adjuster, spring chamber and inspection bowl. */
    part(p,-13,-37,27,10,3,0xF5B968);
    for(int x=-8;x<=8;x+=4)part(p,x,-35,2,6,1,EDGE);
    part(p,-6,-27,13,5,1,PIPE);
    part(p,-16,-23,33,21,5,EDGE);
    part(p,-13,-21,27,16,3,INK);
    for(int y=-18;y<=-10;y+=4)stroke(p,-7,y,7,y-2,2,0xFFD690);
    part(p,-22,-6,45,15,4,EDGE);
    part(p,-20,-4,41,10,2,STEEL);
    coupling(p,-25);
    coupling(p,25);
    part(p,-12,9,25,24,7,PIPE);
    part(p,-9,10,19,19,5,INK);
    part(p,-5,13,3,12,1,EDGE);
    part(p,-4,33,9,5,1,EDGE);
}

static void valve_icon(drawing_t p)
{
    const uint32_t accent=valve_color();
    const bool red=accent==VALVE_RED,green=accent==VALVE_GREEN;
    if(red || green){
        lv_draw_rect_dsc_t d;
        lv_draw_rect_dsc_init(&d);
        d.radius=14;
        d.bg_opa=LV_OPA_TRANSP;
        d.shadow_color=paint(p,accent);
        d.shadow_width=20;
        d.shadow_opa=red?LV_OPA_70:LV_OPA_40;
        lv_area_t a={p.x-22,p.y-25,p.x+22,p.y+13};
        lv_draw_rect(p.layer,&d,&a);
    }
    part(p,-5,-26,11,26,2,accent);
    part(p,-21,-32,43,9,4,accent);
    part(p,-18,-30,37,2,1,TEXT);
    part(p,-22,-12,45,25,5,accent);
    part(p,-20,-10,41,21,4,red?0x81303F:green?0x185A48:STEEL);
    for(int side=-1;side<=1;side+=2){
        coupling(p,side*26);
        stroke(p,side*14,-7,0,0,3,TEXT);
        stroke(p,side*14,7,0,0,3,TEXT);
        stroke(p,side*14,-7,side*14,7,3,TEXT);
    }
    part(p,-5,13,11,5,1,accent);
}

static void meter_icon(drawing_t p)
{
    part(p,-29,-31,59,63,30,PIPE);
    part(p,-26,-28,53,57,27,0x57E3D8);
    part(p,-24,-26,49,53,25,INK);
    for(int i=-2;i<=2;i++){
        int y=-20+3*i*i;
        stroke(p,i*9,y,i*7,y+4,2,EDGE);
    }
    /* An uncalibrated dial pictogram, never a numeric meter reading. */
    stroke(p,0,2,11,-10,3,0x57E3D8);
    part(p,-4,-2,9,9,5,TEXT);
    part(p,-13,10,27,8,2,STEEL);
    for(int i=-2;i<=2;i++)part(p,i*5-1,12,3,4,1,EDGE);
}

static void cartridge_icon(drawing_t p,unsigned index)
{
    part(p,-18,-3,37,50,9,PIPE);
    part(p,-16,-2,33,46,8,INK);
    part(p,-11,5,23,34,4,STEEL);
    /* Distinguish the three positions without implying cartridge type. */
    static const uint32_t media[]={0xA6E5F8,0x77D9CD,0xBAC2DF};
    for(int x=-8;x<=8;x+=4)part(p,x-1,8,2,28,1,media[index]);
    part(p,-23,-10,47,15,3,media[index]);
    part(p,-21,-9,43,3,1,EDGE);
    part(p,-19,3,39,4,1,PIPE);
    for(int i=0;i<=(int)index;i++)
        part(p,8*i-4*(int)index-2,-19,5,5,2,EDGE);
}

static void softener_icon(drawing_t p)
{
    part(p,-20,-17,41,62,12,PIPE);
    part(p,-17,-15,35,57,10,0x544E80);
    part(p,-12,-12,4,49,2,EDGE);
    part(p,-8,-24,17,9,2,STEEL);
    part(p,-19,-37,39,15,4,0xC5ACFF);
    part(p,-15,-34,19,9,2,INK);
    part(p,9,-32,6,6,3,STEEL);
    for(int i=0;i<3;i++)
        stroke(p,-3,14+i*6,11,14+i*6,2,0xD6C7FF);
}

static void house_icon(drawing_t p)
{
    const lv_image_dsc_t *art=p.muted?&water_home_closed:&water_home;
    const int x=p.x-art->header.w/2,y=p.y-art->header.h/2;
    const lv_area_t a={x,y,x+art->header.w-1,y+art->header.h-1};
    lv_draw_image_dsc_t d;
    lv_draw_image_dsc_init(&d);
    d.src=art;
    lv_draw_image(p.layer,&d,&a);
}

static void pipe_section(drawing_t p,int start,int end)
{
    part(p,start,-6,end-start,13,6,STEEL);
    part(p,start,-5,end-start,9,4,PIPE);
    part(p,start+2,-4,end-start-2,2,1,EDGE);
    if(path_state!=WATER_FLOWING)return;
    part(p,start+1,-2,end-start-1,6,2,BLUE);
    for(int x=(int)phase;x<end;x+=48){
        if(x<start || x+16>end)continue;
        part(p,x,-1,16,4,2,0x92E6FF);
        part(p,x+7,-1,9,4,2,0xEEFCFF);
    }
}

static void draw_pipeline(lv_event_t *e)
{
    lv_obj_t *row=lv_event_get_target(e);
    lv_area_t bounds;
    lv_obj_get_coords(row,&bounds);
    int w=lv_area_get_width(&bounds);
    drawing_t p={lv_event_get_layer(e),bounds.x1,bounds.y1+64,false};
    const int split=(2*VALVE+1)*w/(2*NODES);
    const bool closed=path_state==WATER_ISOLATED || path_state==WATER_CONFLICT;
    pipe_section(p,8,split);
    p.muted=closed;
    pipe_section(p,split,w-w/(2*NODES));
    for(unsigned i=0;i<NODES;i++){
        p.muted=closed&&i>VALVE;
        p.x=bounds.x1+(int)(2*i+1)*w/(2*NODES);
        switch(i){
        case REGULATOR:regulator_icon(p);break;
        case VALVE:valve_icon(p);break;
        case METER:meter_icon(p);break;
        case FILTER_1:case FILTER_2:case FILTER_3:cartridge_icon(p,i-FILTER_1);break;
        case SOFTENER:softener_icon(p);break;
        case HOUSE:house_icon(p);break;
        }
        if(i+1<NODES && path_state!=WATER_FLOWING){
            p.x=bounds.x1+(int)(i+1)*w/NODES;
            p.muted=closed&&i>=VALVE;
            coupling(p,0);
        }
    }
}


static lv_obj_t *box(lv_obj_t *p,uint32_t color,lv_flex_flow_t flow,int pad,int gap)
{
    lv_obj_t *o=lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(o,lv_color_hex(color),0);
    lv_obj_set_style_bg_opa(o,LV_OPA_COVER,0);
    lv_obj_set_style_radius(o,6,0);
    lv_obj_set_style_pad_all(o,pad,0);
    lv_obj_set_style_pad_gap(o,gap,0);
    lv_obj_set_flex_flow(o,flow);
    return o;
}
static lv_obj_t *label(lv_obj_t *p,const char *s,uint32_t color)
{
    lv_obj_t *o=lv_label_create(p);
    lv_obj_set_style_text_font(o,&lv_font_montserrat_16,0);
    lv_obj_set_style_text_color(o,lv_color_hex(color),0);
    lv_label_set_text(o,s);
    return o;
}
static void color(lv_obj_t *o,uint32_t c)
{
    lv_obj_set_style_text_color(o,lv_color_hex(c),0);
}
static lv_obj_t *line(lv_obj_t *p,const char *s,uint32_t c)
{
    lv_obj_t *o=label(p,s,c);
    lv_obj_set_width(o,lv_pct(100));
    lv_label_set_long_mode(o,LV_LABEL_LONG_DOT);
    return o;
}
static void number(char *out,size_t size,water_reading_t r,const char *unit)
{
    if(water_reading_valid(r))snprintf(out,size,"%.3f %s",r.value,unit);
    else snprintf(out,size,"-- %s",unit);
}
static const char *valve_text(water_valve_t v)
{
    switch(v){
    case WATER_VALVE_OPEN:return "OPEN (feedback)";
    case WATER_VALVE_CLOSED:return "CLOSED (feedback)";
    case WATER_VALVE_COMMAND_OPEN:return "OPEN command only";
    case WATER_VALVE_COMMAND_CLOSED:return "CLOSED command only";
    default:return "UNKNOWN";
    }
}
static const char *leak_text(water_leak_state_t s)
{
    return s==WATER_WET?"WET":s==WATER_DRY?"DRY":"UNKNOWN";
}
static uint32_t leak_color(water_leak_state_t s)
{
    return s==WATER_WET?RED:s==WATER_DRY?GREEN:YELLOW;
}
static const char *life_text(water_filter_state_t s)
{
    switch(s){
    case WATER_FILTER_NORMAL:return "OK";
    case WATER_FILTER_WARNING:return "DUE SOON";
    case WATER_FILTER_CRITICAL:return "REPLACE";
    case WATER_FILTER_OVERDUE:return "OVERDUE";
    default:return "UNKNOWN";
    }
}
static uint32_t life_color(water_filter_state_t s)
{
    switch(s){
    case WATER_FILTER_NORMAL:return GREEN;
    case WATER_FILTER_WARNING:return YELLOW;
    case WATER_FILTER_CRITICAL:return ORANGE;
    case WATER_FILTER_OVERDUE:return 0xFFA0A5;
    default:return MUTED;
    }
}
void water_overview_close_details(void)
{
    hmi_popup_close(&popup);
}
static void select_node(lv_event_t *e)
{
    selected=*(unsigned *)lv_event_get_user_data(e);
    regen_failed=false;
    service_failed=false;
    if(selected==VALVE && valve_port)poll_command();
    submit_failed=false;
    show_result=false;
    water_overview_close_details();
    update_details();
    product_ui_note_input();
}
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
static lv_obj_t *button(lv_obj_t *p,const char *title,lv_event_cb_t cb,void *arg)
{
    lv_obj_t *b=lv_button_create(p);
    lv_obj_set_style_bg_color(b,lv_color_hex(HEADER),0);
    lv_obj_set_style_pad_all(b,4,0);
    lv_obj_center(label(b,title,TEXT));
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,arg);
    return b;
}
#endif
static lv_obj_t *scroll_list(lv_obj_t *parent)
{
    lv_obj_t *o=box(parent,CARD,LV_FLEX_FLOW_COLUMN,0,3);
    lv_obj_set_width(o,lv_pct(100));
    lv_obj_set_flex_grow(o,1);
    lv_obj_add_flag(o,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(o,LV_DIR_VER);
    return o;
}

static void leak_row(const water_leak_t *sensor)
{
    const water_leak_state_t state=sensor->state;
    lv_obj_t *row=box(leak_list,state==WATER_WET?0x40252E:HEADER,LV_FLEX_FLOW_ROW,6,4);
    lv_obj_set_size(row,lv_pct(100),LV_SIZE_CONTENT);
    lv_obj_set_style_pad_ver(row,5,0);
    lv_obj_set_flex_align(row,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    lv_obj_t *name=label(row,sensor->name?sensor->name:"Unnamed",TEXT);
    lv_obj_set_style_text_font(name,&lv_font_montserrat_14,0);
    lv_obj_set_width(name,0);
    lv_obj_set_flex_grow(name,1);
    lv_label_set_long_mode(name,LV_LABEL_LONG_WRAP);

    lv_obj_t *badge=label(row,leak_text(state),leak_color(state));
    lv_obj_set_style_text_font(badge,&lv_font_montserrat_14,0);
    lv_obj_set_style_pad_hor(badge,7,0);
    lv_obj_set_style_pad_ver(badge,3,0);
    lv_obj_set_style_radius(badge,6,0);
    lv_obj_set_style_bg_color(badge,lv_color_hex(leak_color(state)),0);
    lv_obj_set_style_bg_opa(badge,LV_OPA_20,0);
}

static lv_obj_t *service_row(uint32_t accent)
{
    lv_obj_t *row=box(log_list,0x203446,LV_FLEX_FLOW_COLUMN,7,1);
    lv_obj_set_size(row,lv_pct(100),LV_SIZE_CONTENT);
    lv_obj_set_style_pad_ver(row,2,0);
    lv_obj_set_style_border_side(row,LV_BORDER_SIDE_LEFT,0);
    lv_obj_set_style_border_color(row,lv_color_hex(accent),0);
    lv_obj_set_style_border_width(row,3,0);
    return row;
}

static void history_row(const char *record)
{
    const bool salt=record[0]=='S',replaced=record[1]=='R';
    const uint32_t accent=salt?0xCFACFF:replaced?GREEN:BLUE;
    lv_obj_t *row=service_row(accent);
    lv_obj_set_layout(row,LV_LAYOUT_NONE);
    /* Four full entries and three gaps fit the live 175 px viewport. */
    lv_obj_set_height(row,41);
    lv_obj_t *item=label(row,"Salt",TEXT);
    if(!salt)lv_label_set_text_fmt(item,"Filter %c",record[0]);
    lv_obj_t *action=label(row,salt?"+20 kg":replaced?"Replaced":"Installed",accent);
    lv_obj_set_style_text_font(action,&lv_font_montserrat_14,0);
    lv_obj_align(action,LV_ALIGN_TOP_RIGHT,0,1);

    lv_obj_t *date=label(row,"",MUTED);
    lv_label_set_text_fmt(date,"%.2s.%.2s.%.4s",record+8,record+6,record+2);
    lv_obj_set_style_text_font(date,&lv_font_montserrat_14,0);
    lv_obj_align(date,LV_ALIGN_BOTTOM_LEFT,0,0);
    lv_obj_t *time=label(row,"",MUTED);
    lv_label_set_text_fmt(time,"%.2s:%.2s",record+10,record+12);
    lv_obj_set_style_text_font(time,&lv_font_montserrat_14,0);
    lv_obj_align(time,LV_ALIGN_BOTTOM_RIGHT,0,0);
}

static water_reading_t reading(const gmr_water_t *w,unsigned bit,double value)
{
    return (water_reading_t){(w->state==GMR_WATER_LIVE || w->state==GMR_WATER_HELD) && (w->valid&bit)?WATER_VALID:WATER_MISSING,value};
}

static const char *soft_flag(gmr_soft_flag_t state)
{
    return state==GMR_SOFT_ON?"On":state==GMR_SOFT_OFF?"Off":"--";
}

static void soft_value(char out[24],bool known,double value,const char *unit)
{
    if(!known){snprintf(out,24,"--");return;}
    char text[20];
    snprintf(text,sizeof text,"%.3f",value);
    char *end=text+strlen(text);
    while(end>text && end[-1]=='0')--end;
    if(end>text && end[-1]=='.')--end;
    *end=0;
    snprintf(out,24,"%s%s",text,unit);
}

static void show_softener(const gmr_water_t *w)
{
    const bool independent=w->fresh_sections&((1u<<GMR_WATER_SOFTENER)|(1u<<GMR_WATER_DETAILS));
    softener=(independent || w->state==GMR_WATER_LIVE || w->state==GMR_WATER_HELD)?
             w->softener:(gmr_softener_t){0};
    lv_obj_t *node=node_states[SOFTENER];
    char salt[24];
    soft_value(salt,softener.valid&GMR_SOFT_SALT,softener.salt_pct,"%");
    if((!independent && w->state==GMR_WATER_STALE) || softener.status==GMR_SOFT_OFFLINE)
        lv_label_set_text(node,"OFFLINE");
    else if(softener.status==GMR_SOFT_FAULT)lv_label_set_text(node,"FAULT");
    else if(softener.status==GMR_SOFT_REGENERATING)lv_label_set_text(node,"REGEN");
    else if(softener.status==GMR_SOFT_HOLIDAY)lv_label_set_text(node,"HOLIDAY");
    else if(softener.status==GMR_SOFT_ONLINE && !(softener.valid&GMR_SOFT_SALT))lv_label_set_text(node,"ONLINE");
    else lv_label_set_text_fmt(node,"SALT %s",salt);
    const bool alarm=softener.status==GMR_SOFT_FAULT || softener.status==GMR_SOFT_OFFLINE ||
                     ((softener.valid&GMR_SOFT_SALT) && softener.salt_pct==0);
    color(node,alarm?RED:softener.status || (softener.valid&GMR_SOFT_SALT)?BLUE:YELLOW);
}

static void render_overview(const water_display_data_t *d,const product_service_log_t *history,
                            bool filters_held);

#ifdef HMI_WATER_FIRST_STAMP
static void apply_first_reading(water_display_data_t *data,const product_service_log_t *history)
{
    if(!history->valid)return;
    /* WM1 records are newest first. Only the current cartridge in each
     * position can use the meter window, even if an older row also fits. */
    for(unsigned i=0;i<3;i++){
        for(unsigned j=0;j<history->count && j<6;j++){
            const char *row=history->rows[j];
            if(row[0]!=(char)('1'+i))continue;
            if((row[1]=='I'||row[1]=='R') && strlen(row)==14 &&
               strcmp(row+2,HMI_WATER_FIRST_STAMP)<=0)
                water_filter_apply_meter(&data->filters[i],data->total_m3,HMI_WATER_FIRST_LITRES);
            break;
        }
    }
}
#endif

void water_overview_snapshot(const gmr_water_t *w)
{
    if(!overview||!w)return;
    const bool live=w->state==GMR_WATER_LIVE;
    water_live=live;
    relay_state=live?w->relay:GMR_RELAY_UNKNOWN;
    const uint32_t previous=valve_color();
    protection=live?w->protection:GMR_PROTECTION_UNKNOWN;
    gateway=live?w->gateway:(gmr_valve_gateway_t){0};
    sensors_dry=live && gmr_water_all_dry(w);
    can_stop=gmr_water_can_stop(w);
    manual_on=gmr_water_manual_on(w);
    const bool next_live=gmr_water_live_request(w);
    const bool next_panel=live && w->gateway.hmi_open_permitted==GMR_GUARD_YES;
    if(holding && (live_request!=next_live || panel_request!=next_panel))
        finish_hold(!live?"water_unavailable":!sensors_dry?"leak_or_unknown":
                    !next_panel?"panel_permission_lost":"guard_changed");
    live_request=next_live;
    panel_request=next_panel;
    can_disarm=live_request;
    physical_ready=gmr_water_physical_ready(w);
    if(previous!=valve_color())lv_obj_invalidate(pipeline);
    poll_command();
    water_held=w->state==GMR_WATER_HELD;
    const water_leak_t leaks[]={
        {"Mechanical room",!live?WATER_LEAK_UNKNOWN:w->leak==GMR_WATER_WET?WATER_WET:
            w->leak==GMR_WATER_DRY?WATER_DRY:WATER_LEAK_UNKNOWN},
        {"Leak group",w->group_leak==GMR_WATER_WET?WATER_WET:WATER_DRY}
    };
    water_display_data_t data={
        .valve=!live?WATER_VALVE_UNKNOWN:w->position==GMR_VALVE_CLOSED?WATER_VALVE_CLOSED:
            w->position==GMR_VALVE_OPEN?WATER_VALVE_OPEN:WATER_VALVE_UNKNOWN,
        .flow_lpm=reading(w,GMR_WATER_FLOW,w->flow_lpm),
        .total_m3=reading(w,GMR_WATER_TOTAL,w->total_m3),
        .today_m3=reading(w,GMR_WATER_DAY,w->today_m3),
        .month_m3=reading(w,GMR_WATER_MONTH,w->month_m3),
        .year_m3=reading(w,GMR_WATER_YEAR,w->year_m3),
        .leaks=leaks,.leak_count=live && w->group_leak!=GMR_WATER_UNKNOWN?2:1};
    const bool independent_filters=w->fresh_sections&(1u<<GMR_WATER_FILTERS);
    const bool show_filters=live || water_held || independent_filters ||
                            (w->fresh_sections&(1u<<GMR_WATER_DETAILS));
    for(unsigned i=0;show_filters && i<3;i++){
        const gmr_water_filter_t *src=&w->filters[i];
        water_filter_t *dst=&data.filters[i];
        if(src->model[0])dst->cartridge=src->model;
        if(src->due_date[0])dst->due_date=src->due_date;
        if(src->valid&GMR_FILTER_CAPACITY)
            dst->volume_limit_l=(water_reading_t){WATER_VALID,src->capacity_l};
        if(src->valid&GMR_FILTER_LIFETIME)
            dst->age_limit_days=(water_reading_t){WATER_VALID,src->lifetime_days};
        if(src->valid&GMR_FILTER_PRICE)
            dst->price_cents=(water_reading_t){WATER_VALID,src->price_cents};
        dst->volume_enabled=(src->enabled&GMR_FILTER_VOLUME)!=0;
        dst->time_enabled=(src->enabled&GMR_FILTER_AGE)!=0;
        if(src->valid&GMR_FILTER_VOLUME)
            dst->volume_percent=(water_reading_t){WATER_VALID,src->volume_pct};
        if(src->valid&GMR_FILTER_AGE)
            dst->time_percent=(water_reading_t){WATER_VALID,src->age_pct};
        if(src->valid&GMR_FILTER_LITRES)
            dst->volume_l=(water_reading_t){WATER_VALID,src->volume_l};
        if(src->valid&GMR_FILTER_DAYS)
            dst->age_days=(water_reading_t){WATER_VALID,src->age_days};
    }
    product_service_log_t history={0};
    if(live && service_port)service_port->poll(1,&history);
    else if((live || (w->fresh_sections&(1u<<GMR_WATER_HISTORY))) &&
            w->history.valid && w->history.count<=6){
        history.valid=true;
        history.count=w->history.count;
        memcpy(history.rows,w->history.rows,sizeof history.rows);
    }
#ifdef HMI_WATER_FIRST_STAMP
    if(live)apply_first_reading(&data,&history);
#endif
    render_overview(&data,&history,water_held && !independent_filters);
    show_softener(w);
    const char *relay=!live?"UNKNOWN":w->relay==GMR_RELAY_ON?"RELAY ON":
        w->relay==GMR_RELAY_OFF?"RELAY OFF":"UNKNOWN";
    if(!water_valve_feedback(data.valve)){
        lv_label_set_text(node_states[VALVE],relay);
        color(node_states[VALVE],valve_color());
    }
    if(path_state==WATER_ISOLATED || path_state==WATER_CONFLICT)
        color(node_states[SOFTENER],0xACACAC);
    if(!live){
        const bool offline=w->state==GMR_WATER_STALE;
        const char *status=offline?"OFFLINE":w->state==GMR_WATER_HELD?"LAST":
            w->state==GMR_WATER_INVALID?"NO DATA":"WAITING";
        lv_label_set_text(node_states[METER],status);
        lv_label_set_text(node_states[HOUSE],status);
        color(node_states[METER],offline?RED:YELLOW);
        color(node_states[HOUSE],offline?RED:YELLOW);
    }
    if(hmi_popup_visible(&popup))update_details();
}

static int bar_percent(double used)
{
    return used<0?0:used>=100?100:(int)used;
}

/* Round only the label. Alerts and the bar use the unrounded criteria. */
static void used_text(char *out,size_t size,double p,bool partial)
{
    if(p<0)snprintf(out,size,"--");
    else snprintf(out,size,"%.0f%%%s",round(p),partial?"*":"");
}

static unsigned service_slot(void)
{
    return selected==SOFTENER?4:selected-FILTER_1+1;
}

static bool service_ready(void)
{
    return water_live && (service_result==PRODUCT_REGEN_READY || service_result==PRODUCT_REGEN_REJECTED);
}

static void record_service(void)
{
    if(!service_port || !hmi_popup_visible(&popup) || selected<FILTER_1 || selected>SOFTENER ||
       !service_ready())return;
    service_failed=!service_port->submit(service_slot());
    update_details();
}

static void service_control(hmi_popup_config_t *cfg,unsigned button)
{
    const unsigned slot=service_slot();
    service_result=service_port->poll(slot,NULL);
    cfg->disabled_action=NULL;
    cfg->commands[button].caption=slot==4?"Log 20 kg":"Replace filter";
    cfg->commands[button].color=0x116958;
    cfg->commands[button].hold_ms=2000;
    cfg->commands[button].press=service_ready()?record_service:NULL;
    const char *hint=NULL;
    if(!water_live)hint="Waiting for Water";
    else if(button && (regen_result==PRODUCT_REGEN_PENDING || regen_result==PRODUCT_REGEN_UNKNOWN))
        hint=cfg->footer_hint;
    else if(service_result==PRODUCT_REGEN_PENDING)hint="Waiting for HA";
    else if(service_result==PRODUCT_REGEN_REQUESTED)hint=slot==4?"Recorded +20 kg":"Recorded in HA";
    else if(service_result==PRODUCT_REGEN_UNKNOWN)hint="Check HA log";
    else if(service_result==PRODUCT_REGEN_REJECTED)hint="Record rejected";
    else if(service_failed)hint="Not sent";
    else if(!service_ready())hint=button?cfg->footer_hint:"Log unavailable";
    else if(!button)hint="Hold 2 s to record";
    else if(regen_result==PRODUCT_REGEN_READY)hint="Hold either for 2 s";
    else if(regen_result==PRODUCT_REGEN_BLOCKED)hint="Hold 2 s to log salt";
    if(hint)cfg->footer_hint=hint;
}

static void filter_rows(hmi_popup_config_t *cfg,const filter_info_t *info)
{
    cfg->disabled_action="Replace filter";
    cfg->footer_hint="HA events not linked";
    hmi_popup_row_t *r=cfg->rows;
    r[0]=(hmi_popup_row_t){.kind=HMI_POPUP_FIELD,.name="Cartridge",.value=info->model};
    r[1]=(hmi_popup_row_t){.kind=HMI_POPUP_FIELD,.name="Unit price",.value=info->price,.divider=true};
    for(unsigned i=0;i<2;i++){
        const water_reading_t ratio=info->ratio[i];
        const uint32_t c=life_color(water_filter_criterion(true,ratio));
        r[2+i*2]=(hmi_popup_row_t){
            .kind=HMI_POPUP_RANGE,.name=i?"Age":"Filtered",.value=info->usage[i],
            .percent=water_reading_valid(ratio)?ratio.value:NAN,.color=c};
        r[3+i*2]=(hmi_popup_row_t){
            .kind=HMI_POPUP_SECONDARY,.name=i?"Days left":"Litres left",
            .value=info->remaining[i],.color=info->remaining[i][0]=='-'?MUTED:c,.divider=true};
    }
    r[6]=(hmi_popup_row_t){.kind=HMI_POPUP_FIELD,
        .name=info->simulated?"Last service":info->estimate?"Est. change":"Time limit",.value=info->date};
    if(info->partial_volume)
        r[7]=(hmi_popup_row_t){.kind=HMI_POPUP_NOTE,.value="Measured since first meter reading."};
    else if(info->missing_volume)
        r[7]=(hmi_popup_row_t){.kind=HMI_POPUP_NOTE,.value="Filtered volume unavailable."};
}

static bool regen_ready(void)
{
    return water_live && (regen_result==PRODUCT_REGEN_READY || regen_result==PRODUCT_REGEN_REJECTED);
}

static void request_regeneration(void)
{
    if(selected!=SOFTENER || !hmi_popup_visible(&popup) || !regen_port || !regen_ready())return;
    regen_failed=!regen_port->submit();
    update_details();
}

static void softener_controls(hmi_popup_config_t *cfg)
{
    if(!regen_port){
        cfg->disabled_action="Add 20 kg salt";
        cfg->footer_hint="HA events not linked";
        return;
    }
    regen_result=regen_port->poll();
    const bool running=water_live && (softener.status==GMR_SOFT_REGENERATING ||
        softener.enabled==GMR_SOFT_ON || ((softener.valid&GMR_SOFT_PROGRESS) && softener.regen_pct>0));
    cfg->commands[0].caption="Regenerate";
    cfg->commands[0].color=0x176CB1;
    cfg->commands[0].hold_ms=2000;
    cfg->commands[0].press=!running && regen_ready()?request_regeneration:NULL;
    cfg->footer_hint=running?"Regeneration active":
        regen_result==PRODUCT_REGEN_PENDING?"Waiting for HA":
        regen_result==PRODUCT_REGEN_REQUESTED?"Request accepted":
        regen_result==PRODUCT_REGEN_UNKNOWN?"Start unconfirmed":
        !regen_ready()?"Start unavailable":
        regen_failed?"Not sent - hold 2 s":
        regen_result==PRODUCT_REGEN_REJECTED?"Rejected - hold 2 s":
        "Hold 2 s to start";
}

static void softener_rows(hmi_popup_config_t *cfg,char values[5][24])
{
    const gmr_softener_t *s=&softener;
    soft_value(values[0],s->valid&GMR_SOFT_AVAILABLE,s->available_l," L");
    soft_value(values[1],s->valid&GMR_SOFT_FLOW,s->flow_lpm," L/min");
    soft_value(values[2],s->valid&GMR_SOFT_DAYS,s->regen_days," d");
    soft_value(values[3],s->valid&GMR_SOFT_ADDED,s->added_kg," kg");
    soft_value(values[4],s->valid&GMR_SOFT_REFILL,s->refill_days," d ago");
    softener_controls(cfg);
    cfg->name_width=196;
    hmi_popup_row_t *r=cfg->rows;
    r[0]=(hmi_popup_row_t){.kind=HMI_POPUP_RANGE,.name="Salt level",
        .percent=s->valid&GMR_SOFT_SALT?s->salt_pct:NAN,.color=s->salt_pct==0?RED:BLUE};
    r[1]=(hmi_popup_row_t){.kind=HMI_POPUP_SECONDARY,.name="Salt added",.value=values[3]};
    r[2]=(hmi_popup_row_t){.kind=HMI_POPUP_SECONDARY,.name="Last refill",.value=values[4],.divider=true};
    r[3]=(hmi_popup_row_t){.kind=HMI_POPUP_FIELD,.name="Soft water",.value=values[0]};
    r[4]=(hmi_popup_row_t){.kind=HMI_POPUP_SECONDARY,.name="Softener flow",.value=values[1]};
    r[5]=(hmi_popup_row_t){.kind=HMI_POPUP_RANGE,.name="Regeneration",
        .percent=s->valid&GMR_SOFT_PROGRESS?s->regen_pct:NAN};
    r[6]=(hmi_popup_row_t){.kind=HMI_POPUP_SECONDARY,.name="Next regeneration",.value=values[2]};
    r[7]=(hmi_popup_row_t){.kind=HMI_POPUP_SECONDARY,.name="Regeneration enabled",.value=soft_flag(s->enabled)};
    r[8]=(hmi_popup_row_t){.kind=HMI_POPUP_SECONDARY,.name="Holiday mode",.value=soft_flag(s->holiday)};
    if(s->status){
        static const char *const labels[]={"--","Online","Offline","Regenerating","Holiday","Fault"};
        const bool alarm=s->status==GMR_SOFT_FAULT || s->status==GMR_SOFT_OFFLINE;
        cfg->status=labels[s->status];
        cfg->status_color=alarm?RED:BLUE;
    }
}

static void poll_command(void)
{
    valve_result=valve_port && valve_port->submit && valve_port->poll?
        valve_port->poll():PRODUCT_VALVE_OFFLINE;
}

static bool control_available(void)
{
    return water_live && valve_result!=PRODUCT_VALVE_OFFLINE &&
           valve_result!=PRODUCT_VALVE_PENDING;
}

static bool request_only(void)
{
    return valve_port && valve_port->live_request_only;
}

static bool permitted(product_valve_command_t command)
{
    if(!control_available())return false;
    if(command==PRODUCT_VALVE_ON)return request_only() && manual_on;
    if(command==PRODUCT_VALVE_OFF)return can_stop && (!request_only() || relay_state==GMR_RELAY_ON);
    if(command==PRODUCT_VALVE_DISARM)return valve_port->supports_disarm && can_disarm;
    return false;
}

static void request_valve(product_valve_command_t command)
{
    if(!hmi_popup_visible(&popup) || selected!=VALVE || !permitted(command))return;
    submit_failed=!valve_port->submit(command);
    requested=command;
    show_result=!submit_failed;
    poll_command();
    update_details();
}

static void relay_on(void){request_valve(PRODUCT_VALVE_ON);}
static void relay_off(void){request_valve(PRODUCT_VALVE_OFF);}
/* Stretch the remaining arc over a full new hold. The countdown and the
 * command path always use time since the most recent pointer press. */
static uint32_t ring_level(void)
{
    return ring_origin+(5000-ring_origin)*hold_progress/5000;
}

/* Trace the rounded 320 x 60 button clockwise from its top centre.
 * The last coordinate of each point is distance along the outline. */
static void draw_hold(lv_event_t *event)
{
    const uint32_t level=ring_level();
    if(!level)return;
    static const int points[][3]={
        {160,2,0},{305,2,145},{311,4,151},{315,8,157},{317,14,163},
        {317,45,194},{315,51,200},{311,55,206},{305,57,212},
        {14,57,503},{8,55,509},{4,51,515},{2,45,521},
        {2,14,552},{4,8,558},{8,4,564},{14,2,570},{160,2,716}
    };
    lv_area_t bounds;
    lv_obj_get_coords(hold_button,&bounds);
    drawing_t p={lv_event_get_layer(event),bounds.x1,bounds.y1,false};
    const int limit=(int)level*716/5000;
    for(unsigned i=1;i<sizeof points/sizeof points[0];i++){
        const int *a=points[i-1],*b=points[i];
        if(limit<=a[2])break;
        const int span=b[2]-a[2],used=limit<b[2]?limit-a[2]:span;
        stroke(p,a[0],a[1],a[0]+(b[0]-a[0])*used/span,a[1]+(b[1]-a[1])*used/span,4,0x70E1FF);
    }
}

static void pulse_hold(void *obj,int32_t opacity)
{
    lv_obj_set_style_opa(obj,(lv_opa_t)opacity,0);
}

static void pulse_waiting(bool active)
{
    if(pulsing==active)return;
    pulsing=active;
    if(!active){
        lv_anim_delete(hold_button,pulse_hold);
        pulse_hold(hold_button,LV_OPA_COVER);
        return;
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a,hold_button);
    lv_anim_set_exec_cb(&a,pulse_hold);
    lv_anim_set_values(&a,LV_OPA_COVER,LV_OPA_60);
    lv_anim_set_duration(&a,650);
    lv_anim_set_reverse_duration(&a,650);
    lv_anim_set_repeat_count(&a,LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&a);
}

static void draw_drain(void *button,int32_t level)
{
    ring_origin=(uint32_t)level;
    lv_obj_invalidate(button);
}

static void reset_ring(void)
{
    if(hold_button && ring_origin)lv_anim_delete(hold_button,draw_drain);
    ring_origin=0;
}

static void drain_ring(uint32_t from)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a,hold_button);
    lv_anim_set_exec_cb(&a,draw_drain);
    lv_anim_set_values(&a,(int32_t)from,0);
    lv_anim_set_duration(&a,from);
    lv_anim_start(&a);
}

static void finish_hold(const char *reason)
{
    pulse_waiting(false);
    reset_ring();
    if(holding){
        const uint32_t now=lv_tick_get();
        const bool released=valve_port && valve_port->submit && valve_port->submit(PRODUCT_VALVE_RELEASE);
#ifdef ESP_PLATFORM
        ESP_LOGI("water","HMI_HOLD end=%s ms=%lu touch_gap_ms=%lu release_queued=%d",
                 reason,(unsigned long)(now-hold_started),(unsigned long)(now-hold_last),(int)released);
#else
        (void)now;(void)reason;(void)released;
#endif
    }
    holding=false;
    hold_progress=0;
}

static void end_hold(void)
{
    finish_hold("popup_closed");
}

static const char *gateway_status(void)
{
    if(manual_on)return "Ready / Manual lock";
    if(gateway.ready==GMR_GUARD_NO)return "Offline";
    if(gateway.ready!=GMR_GUARD_YES)return "Unknown";
    if(gateway.lock_pending==GMR_GUARD_YES)return "Lock pending";
    if(gateway.open_pending==GMR_GUARD_YES)return "Opening pending";
    if(!gateway.lock_pending || !gateway.open_pending || !gateway.locked)return "Incomplete";
    return gateway.locked==GMR_GUARD_YES?"Ready / Locked":"Ready / Unlocked";
}

static void update_hold(void)
{
    const bool waiting=valve_result==PRODUCT_VALVE_PENDING && requested==PRODUCT_VALVE_DISARM;
    const bool enabled=permitted(PRODUCT_VALVE_DISARM);
    if(!enabled && (holding || ring_origin))
        finish_hold(valve_result==PRODUCT_VALVE_PENDING?"complete_queued":
                    valve_result==PRODUCT_VALVE_OFFLINE?"control_offline":"guard_changed");
    const char *hint;
    uint32_t tint=MUTED;
    if(holding){
        static const char *const opening[]={"Disarm and open in 5...","Disarm and open in 4...","Disarm and open in 3...",
                                            "Disarm and open in 2...","Disarm and open in 1..."};
        hint=opening[hold_progress<5000?hold_progress/1000:4];
        tint=0x70E1FF;
    }else if(leak_state==WATER_WET){hint="Leak detected - check sensors";tint=RED;}
    else if(!sensors_dry)hint="Waiting for dry sensors";
    else if(waiting){hint="Waiting for AppDaemon...";tint=BLUE;}
    else if(gateway.ready!=GMR_GUARD_YES || gateway.locked!=GMR_GUARD_YES ||
            gateway.lock_pending!=GMR_GUARD_NO || gateway.open_pending!=GMR_GUARD_NO ||
            gateway.open_permitted!=GMR_GUARD_YES)hint="Check gateway and lock";
    else if(!can_disarm)hint="Check relay, position and flow";
    else if(!valve_port || !valve_port->supports_disarm)hint="Read only";
    else if(!enabled)hint=panel_request?"Check MQTT account or connection":"Control offline";
    else if(submit_failed){hint="Hold interrupted - try again";tint=YELLOW;}
    else if(show_result && requested==PRODUCT_VALVE_DISARM){
        hint="Disarm unconfirmed";tint=YELLOW;
    }else{hint="Hold 5s to disarm and open the valve";tint=TEXT;}
    if(strcmp(lv_label_get_text(hold_hint),hint))lv_label_set_text(hold_hint,hint);
    color(hold_hint,tint);
    if(enabled)lv_obj_remove_state(hold_button,LV_STATE_DISABLED);
    else lv_obj_add_state(hold_button,LV_STATE_DISABLED);
    pulse_waiting(waiting && sensors_dry);
    if(waiting)hold_progress=5000;
    else if(!holding)hold_progress=0;
    lv_obj_invalidate(hold_button);
}

static void hold_touch(lv_event_t *e)
{
    const lv_event_code_t event=lv_event_get_code(e);
    /* Only a pressed pointer on this visible target can start or advance a
     * request. A lost contact cannot resume the hold after focus returns. */
    lv_indev_t *indev=lv_indev_active();
    bool inside=selected==VALVE && hmi_popup_visible(&popup) && lv_obj_is_visible(hold_button) &&
                indev && lv_indev_get_type(indev)==LV_INDEV_TYPE_POINTER;
    if(inside){
        lv_point_t pt;
        lv_indev_get_point(indev,&pt);
        inside=lv_obj_hit_test(hold_button,&pt);
    }
    if(!inside || lv_indev_get_state(indev)!=LV_INDEV_STATE_PRESSED){
        if(holding){
            const uint32_t from=ring_level();
            const bool released=inside && event==LV_EVENT_RELEASED &&
                lv_tick_get()-hold_last<750 && permitted(PRODUCT_VALVE_DISARM);
            end_hold();
            if(released && from)drain_ring(from);
            update_hold();
        }
        return;
    }
    if(event==LV_EVENT_PRESSED){
        if(holding || !permitted(PRODUCT_VALVE_DISARM))return;
        product_ui_note_input();
        const uint32_t from=ring_origin;
        reset_ring();
        show_result=false;
        holding=valve_port->submit(PRODUCT_VALVE_OPEN_PRESS);
        if(holding)ring_origin=from;
        submit_failed=!holding;
        hold_started=hold_last=hold_pulse=lv_tick_get();
        hold_progress=0;
        update_hold();
        return;
    }
    if(!holding)return;
    const uint32_t now=lv_tick_get();
    if(event!=LV_EVENT_PRESSING || now-hold_last>=750 || !permitted(PRODUCT_VALVE_DISARM)){
        end_hold();
        update_hold();
        return;
    }
    hold_last=now;
    const uint32_t elapsed=now-hold_started;
    /* Allow for dispatch jitter. Both endpoints require at least five seconds. */
    if(elapsed>=5250u){
        /* Complete one virtual press, then release even if the finger stays down. */
        request_valve(PRODUCT_VALVE_DISARM);
        end_hold();
        update_hold();
        return;
    }
    if(now-hold_pulse>=250 && elapsed<4850){
        if(!valve_port->submit(PRODUCT_VALVE_HOLD)){
            submit_failed=true;
            end_hold();
            update_hold();
            return;
        }
        hold_pulse=now;
    }
    if(elapsed-hold_progress>=35){
        hold_progress=elapsed<5000?elapsed:4999;
        update_hold();
    }
}

static void bind_hold(void)
{
    if(!hold_panel){
        hold_panel=box(lv_obj_get_parent(popup.footer),CARD,LV_FLEX_FLOW_COLUMN,4,10);
        lv_obj_set_size(hold_panel,lv_pct(100),LV_SIZE_CONTENT);
        lv_obj_set_flex_align(hold_panel,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
        hold_hint=label(hold_panel,"",TEXT);
        hold_button=lv_button_create(hold_panel);
        lv_obj_remove_style_all(hold_button);
        lv_obj_set_size(hold_button,320,60);
        lv_obj_set_style_bg_opa(hold_button,LV_OPA_COVER,0);
        lv_obj_set_style_bg_color(hold_button,lv_color_hex(0x176CB1),0);
        lv_obj_set_style_bg_color(hold_button,lv_color_hex(0x15588D),LV_STATE_PRESSED);
        lv_obj_set_style_bg_color(hold_button,lv_color_hex(0x293F55),LV_STATE_DISABLED);
        lv_obj_set_style_radius(hold_button,14,0);
        lv_obj_set_style_border_width(hold_button,1,0);
        lv_obj_set_style_border_color(hold_button,lv_color_hex(0x478DB5),0);
        lv_obj_add_flag(hold_button,LV_OBJ_FLAG_PRESS_LOCK);
        hold_caption=label(hold_button,"DISARM",TEXT);
        lv_obj_center(hold_caption);
        lv_obj_add_event_cb(hold_button,draw_hold,LV_EVENT_DRAW_POST,NULL);
        lv_obj_add_event_cb(hold_button,hold_touch,LV_EVENT_PRESSED,NULL);
        lv_obj_add_event_cb(hold_button,hold_touch,LV_EVENT_PRESSING,NULL);
        lv_obj_add_event_cb(hold_button,hold_touch,LV_EVENT_PRESS_LOST,NULL);
        lv_obj_add_event_cb(hold_button,hold_touch,LV_EVENT_RELEASED,NULL);
    }
    const char *caption="DISARM";
    if(strcmp(lv_label_get_text(hold_caption),caption))lv_label_set_text(hold_caption,caption);
    lv_obj_remove_flag(hold_panel,LV_OBJ_FLAG_HIDDEN);
    update_hold();
}

static void valve_controls(hmi_popup_config_t *cfg)
{
    cfg->title="Main valve";
    if(protection==GMR_PROTECTION_ARMED){bind_hold();return;}
    if(protection!=GMR_PROTECTION_DISARMED)return;
    const bool on=relay_state==GMR_RELAY_ON,off=relay_state==GMR_RELAY_OFF;
    if(!on && !off)return;
    /* Keep touch targets distinct. A release on a hidden target cannot
     * trigger the opposite command if feedback changes during a press. */
    if(on){
        cfg->commands[1].caption="Close";
        cfg->commands[1].color=0xB63340;
        cfg->commands[1].press=permitted(PRODUCT_VALVE_OFF)?relay_off:NULL;
    }else{
        cfg->commands[0].caption="Open";
        cfg->commands[0].color=0x13784C;
        cfg->commands[0].press=permitted(PRODUCT_VALVE_ON)?relay_on:NULL;
    }
    const bool observed=show_result && valve_result==PRODUCT_VALVE_OBSERVED &&
                        (requested==PRODUCT_VALVE_OFF?off:on);
    cfg->footer_hint=!valve_port?"Read only":
        valve_result==PRODUCT_VALVE_PENDING?"Waiting for confirmation":
        valve_result==PRODUCT_VALVE_OFFLINE?"Control offline":
        submit_failed?"Not sent":
        show_result && valve_result==PRODUCT_VALVE_REJECTED?"Rejected":
        show_result && valve_result==PRODUCT_VALVE_UNKNOWN?"Unconfirmed":
        observed?"Relay confirmed":
        !cfg->commands[0].press && !cfg->commands[1].press?"Control blocked":
        "Manual control";
}

void water_overview_poll_valve(void)
{
    if(selected>=FILTER_1 && selected<=SOFTENER && hmi_popup_visible(&popup)){
        if((selected==SOFTENER && regen_port && regen_port->poll()!=regen_result) ||
           (service_port && service_port->poll(service_slot(),NULL)!=service_result))update_details();
        return;
    }
    const product_valve_state_t old=valve_result;
    poll_command();
    if(selected==VALVE && hmi_popup_visible(&popup) && old!=valve_result)
        update_details();
}

static void update_details(void)
{
    if(selected!=VALVE || protection!=GMR_PROTECTION_ARMED){
        finish_hold(selected!=VALVE?"page_changed":"guard_changed");
        if(hold_panel)lv_obj_add_flag(hold_panel,LV_OBJ_FLAG_HIDDEN);
    }
    char title[48],values[5][24];
    hmi_popup_config_t cfg={
        .title=names[selected],.status=lv_label_get_text(node_states[selected]),
        .status_color=lv_color_to_u32(lv_obj_get_style_text_color(node_states[selected],0))&0xFFFFFF};
    if(water_held){
        cfg.alert="Last reading - leak unknown";
        cfg.alert_color=YELLOW;
    }else if(leak_state!=WATER_DRY){
        cfg.alert=leak_state==WATER_WET?"LEAK DETECTED":"Leak unknown";
        cfg.alert_color=leak_color(leak_state);
    }
    hmi_popup_row_t *r=cfg.rows;
    switch(selected){
    case FILTER_1:case FILTER_2:case FILTER_3:{
        const unsigned i=selected-FILTER_1;
        if(filter_types[i][0]){
            snprintf(title,sizeof title,"%s  /  %s",names[selected],filter_types[i]);
            cfg.title=title;
        }
        filter_rows(&cfg,&filter_info[i]);
        if(service_port)service_control(&cfg,0);
        break;
    }
    case SOFTENER:
        softener_rows(&cfg,values);
        if(service_port)service_control(&cfg,regen_port?1:0);
        break;
    case REGULATOR:
        cfg.name_width=184;
        r[0]=(hmi_popup_row_t){.kind=HMI_POPUP_FIELD,.name="Manual setting",.value=SETTING_DETAIL};
        r[1]=(hmi_popup_row_t){.kind=HMI_POPUP_FIELD,.name="Live pressure",.value="Unavailable"};
        r[2]=(hmi_popup_row_t){.kind=HMI_POPUP_NOTE,.value="Adjusted by hand before the main valve."};
        break;
    case VALVE:{
        valve_controls(&cfg);
        if(relay_state==GMR_RELAY_ON)cfg.status_color=GREEN;
        if(relay_state==GMR_RELAY_OFF)cfg.status_color=RED;
        cfg.name_width=184;
        unsigned n=0;
        r[n++]=(hmi_popup_row_t){.kind=HMI_POPUP_FIELD,.name="Main valve relay",
            .value=relay_state==GMR_RELAY_ON?"ON":relay_state==GMR_RELAY_OFF?"OFF":"UNKNOWN",
            .color=relay_state==GMR_RELAY_ON?GREEN:relay_state==GMR_RELAY_OFF?RED:YELLOW};
        if(protection!=GMR_PROTECTION_UNKNOWN)
            r[n++]=(hmi_popup_row_t){.kind=HMI_POPUP_FIELD,.name="Protection",
                .value=protection==GMR_PROTECTION_ARMED?"Armed":"Disarmed",
                .color=manual_on?VALVE_GREEN:valve_color()};
        else r[n++]=(hmi_popup_row_t){.kind=HMI_POPUP_FIELD,.name="Protection",.value="Unavailable",.color=YELLOW};
        r[n++]=(hmi_popup_row_t){.kind=HMI_POPUP_FIELD,.name="Leak sensors",
            .value=leak_state==WATER_WET?"Wet":sensors_dry?"Dry":"Unknown",
            .color=leak_state==WATER_WET?RED:sensors_dry?GREEN:YELLOW};
        r[n++]=(hmi_popup_row_t){.kind=HMI_POPUP_FIELD,.name="Gateway",
            .value=gateway_status(),.color=can_stop || manual_on || physical_ready || can_disarm?TEXT:YELLOW};
        r[n++]=(hmi_popup_row_t){.kind=HMI_POPUP_FIELD,.name="Physical reset",
            .value=physical_ready?"Eligible":!gateway.open_permitted?"Unknown":
                gateway.open_pending==GMR_GUARD_YES?"Pending":"Blocked",
            .color=physical_ready?GREEN:MUTED};
        if(protection==GMR_PROTECTION_ARMED && !live_request)
            r[n++]=(hmi_popup_row_t){.kind=HMI_POPUP_FIELD,.name="Panel disarm",
                .value=valve_result==PRODUCT_VALVE_PENDING?"Waiting for AppDaemon":
                    !gateway.hmi_open_permitted?"Unavailable":"Blocked",.color=YELLOW};
        if(water_valve_feedback(valve))
            r[n++]=(hmi_popup_row_t){.kind=HMI_POPUP_FIELD,.name="Physical position",.value=valve_text(valve)};
        if(path_state==WATER_CONFLICT)
            r[n++]=(hmi_popup_row_t){.kind=HMI_POPUP_NOTE,.color=RED,
                .value=valve==WATER_VALVE_CLOSED?"Flow detected with valve closed.":"Flow detected with relay OFF."};
        break;
    }
    case METER:{
        static const char *const labels[]={"Current flow","Cumulative meter","Today","Month","Year"};
        cfg.name_width=184;
        for(unsigned i=0;i<5;i++)
            r[i]=(hmi_popup_row_t){.kind=HMI_POPUP_FIELD,.name=labels[i],
                .value=lv_label_get_text(metric[i]),.divider=i==1};
        r[5]=(hmi_popup_row_t){.kind=HMI_POPUP_NOTE,.value="Initial periods may be partial."};
        break;
    }
    case HOUSE:
        r[0]=(hmi_popup_row_t){.kind=HMI_POPUP_FIELD,.name="Flow",.value=lv_label_get_text(metric[0])};
        r[1]=(hmi_popup_row_t){.kind=HMI_POPUP_FIELD,.name="Month",.value=lv_label_get_text(metric[3])};
        break;
    }
    hmi_popup_show(&popup,&cfg);
}

static void filter_details(unsigned index,const water_filter_t *f,const char *litres,const char *days,bool simulated)
{
    filter_info_t *info=&filter_info[index];
    const water_reading_t limits[]={f->volume_limit_l,f->age_limit_days};
    const water_reading_t used[]={f->volume_l,f->age_days};
    const char *units[]={"L","days"};
    info->ratio[0]=f->volume_enabled?f->volume_percent:(water_reading_t){0};
    info->ratio[1]=f->time_enabled?f->time_percent:(water_reading_t){0};
    info->missing_volume=f->volume_enabled&&!water_reading_valid(f->volume_l);
    info->partial_volume=f->partial_volume;
    info->simulated=simulated;
    info->estimate=!f->partial_volume && water_reading_valid(water_remaining(f->volume_l,f->volume_limit_l)) &&
        f->volume_l.value>0 && water_reading_valid(f->age_days) && f->age_days.value>0;
    const char *date=simulated?f->last_service:f->due_date;
    snprintf(info->date,sizeof info->date,"%s",date?date:"--");
    snprintf(info->model,sizeof info->model,"%s",f->cartridge?f->cartridge:"--");
    if(water_reading_valid(f->price_cents))
        snprintf(info->price,sizeof info->price,"%.2f EUR",f->price_cents.value/100.0);
    else strcpy(info->price,"--");
    for(unsigned i=0;i<2;i++){
        char limit[16]="--";
        if(water_reading_valid(limits[i]))snprintf(limit,sizeof limit,"%.0f",limits[i].value);
        snprintf(info->usage[i],sizeof info->usage[i],"%s / %s %s",i?days:litres,limit,units[i]);
        const water_reading_t left=water_remaining(used[i],limits[i]);
        if(!i && f->partial_volume)strcpy(info->remaining[i],"--");
        else if(water_reading_valid(left))
            snprintf(info->remaining[i],sizeof info->remaining[i],i?"%.0f days":"%.1f L",left.value);
        else strcpy(info->remaining[i],"--");
    }
}

static void filter_value(lv_obj_t *cell,water_reading_t used,water_reading_t limit,unsigned column)
{
    char amount[32]="--",maximum[16]="--",text[56];
    if(water_reading_valid(used))snprintf(amount,sizeof amount,"%.0f",used.value);
    if(water_reading_valid(limit) && limit.value>0)snprintf(maximum,sizeof maximum,"%.0f",limit.value);
    snprintf(text,sizeof text,"%s/%s %s",amount,maximum,column?"d":"L");
    const lv_font_t *font=&lv_font_montserrat_14;
    if(lv_text_get_width(text,strlen(text),font,0)>filter_widths[column]-3)
        font=&lv_font_montserrat_12;
    lv_obj_set_style_text_font(cell,font,0);
    lv_label_set_text(cell,text);
}

void water_overview_render(const water_display_data_t *d)
{
    if(!overview)return;
    water_live=water_held=false;
    relay_state=GMR_RELAY_UNKNOWN;
    if(protection!=GMR_PROTECTION_UNKNOWN)lv_obj_invalidate(pipeline);
    protection=GMR_PROTECTION_UNKNOWN;
    physical_ready=live_request=panel_request=manual_on=false;
    gateway=(gmr_valve_gateway_t){0};
    sensors_dry=can_stop=can_disarm=false;
    softener=(gmr_softener_t){0};
    render_overview(d,NULL,false);
    if(hmi_popup_visible(&popup))update_details();
}

static void render_overview(const water_display_data_t *d,const product_service_log_t *history,
                            bool filters_held)
{
    if(!overview)return;
    const water_display_data_t empty={0};
    if(!d)d=&empty;
#if !CONFIG_HMI_DEVELOPMENT_SIMULATOR
    if(d->simulated)d=&empty;
#endif
    char flow[40],total[40],month[40],today[40],year[40];
    number(today,sizeof today,d->today_m3,"m3");
    number(year,sizeof year,d->year_m3,"m3");
    number(flow,sizeof flow,d->flow_lpm,"L/min");
    number(total,sizeof total,d->total_m3,"m3");
    number(month,sizeof month,d->month_m3,"m3");
    const water_path_t next=water_held?water_path(WATER_VALVE_UNKNOWN,(water_reading_t){WATER_MISSING,0}):
        water_path(relay_state==GMR_RELAY_OFF?WATER_RELAY_OFF:d->valve,d->flow_lpm);
    if(path_state!=next){
        path_state=next;
        if(flow_timer){
            if(next==WATER_FLOWING)lv_timer_resume(flow_timer);
            else lv_timer_pause(flow_timer);
        }
        lv_obj_invalidate(pipeline);
    }
    lv_label_set_text(metric[0],flow);
    lv_label_set_text(metric[1],total);
    lv_label_set_text(metric[2],today);
    lv_label_set_text(metric[3],month);
    lv_label_set_text(metric[4],year);
    for(unsigned i=0;i<5;i++)color(metric[i],water_held?YELLOW:BLUE);
    lv_label_set_text(node_states[REGULATOR],SETTING_TEXT);
    color(node_states[REGULATOR],EDGE);
    valve=d->valve;
    lv_label_set_text(node_states[VALVE],water_valve_feedback(d->valve)?
        (d->valve==WATER_VALVE_OPEN?"OPEN":"CLOSED"):
        d->valve==WATER_VALVE_COMMAND_OPEN||d->valve==WATER_VALVE_COMMAND_CLOSED?"CMD ONLY":"UNKNOWN");
    color(node_states[VALVE],valve_color());
    lv_label_set_text(node_states[METER],water_reading_valid(d->flow_lpm)?
        (d->flow_lpm.value>0?"FLOW >":"NO FLOW"):"UNKNOWN");
    color(node_states[METER],water_reading_valid(d->flow_lpm)?BLUE:YELLOW);
    lv_label_set_text(node_states[SOFTENER],d->softener_status?d->softener_status:"UNKNOWN");
    lv_label_set_text(node_states[HOUSE],water_reading_valid(d->flow_lpm)?
        (d->flow_lpm.value>0?"FLOW >":"NO FLOW"):"UNKNOWN");
    if(next==WATER_CONFLICT)lv_label_set_text(node_states[HOUSE],"FLOW !");
    color(node_states[HOUSE],next==WATER_CONFLICT?RED:MUTED);

    const water_leak_state_t ls=water_leak_summary(d->leaks,d->leak_count);
    leak_state=ls;
    lv_label_set_text(leak_title,ls==WATER_WET?"Leak detected":ls==WATER_DRY?"Leak sensors":"Leak status unknown");
    color(leak_title,ls==WATER_DRY?TEXT:leak_color(ls));
    lv_obj_clean(leak_list);
    if(!d->leaks||!d->leak_count)line(leak_list,"No sensor data",MUTED);
    else for(size_t i=0;i<d->leak_count;i++)leak_row(&d->leaks[i]);

    bool partial=false;
    for(unsigned i=0;i<3;i++){
        const water_filter_t *f=&d->filters[i];
        set_filter_type(i,f->cartridge);
        water_filter_state_t s=water_filter_state(f);
        if(filters_held && s==WATER_FILTER_NORMAL)s=WATER_FILTER_UNKNOWN;
        const bool overdue=s==WATER_FILTER_OVERDUE;
        lv_obj_set_style_bg_color(filter_card[i],lv_color_hex(overdue?0x502A36:0x1C394F),0);
        lv_obj_set_style_border_color(filter_card[i],lv_color_hex(overdue?0xAB5965:0x305773),0);
        lv_obj_set_style_bg_color(filter_number[i],lv_color_hex(overdue?0x793746:0x154C65),0);
        const double percent=water_filter_percent(f);
        lv_label_set_text(node_states[FILTER_1+i],life_text(s));
        color(node_states[FILTER_1+i],life_color(s));
        char litres[32]="--",days[16]="--",used[32]="--";
        if(water_reading_valid(f->volume_l))
            snprintf(litres,sizeof litres,"%.1f",f->volume_l.value);
        if(water_reading_valid(f->age_days))
            snprintf(days,sizeof days,"%.0f",f->age_days.value);
        const bool incomplete=percent>=0 && water_filter_incomplete(f);
        partial|=incomplete;
        used_text(used,sizeof used,percent,incomplete);
        if(!d->simulated && f->cartridge)lv_label_set_text(filter_id[i],f->cartridge);
        else lv_label_set_text_fmt(filter_id[i],"F%u",i+1);
        filter_value(filter_volume[i],f->volume_l,f->volume_limit_l,0);
        filter_value(filter_age[i],f->age_days,f->age_limit_days,1);
        color(filter_volume[i],water_reading_valid(f->volume_l)?
            life_color(water_filter_criterion(f->volume_enabled,f->volume_percent)):MUTED);
        color(filter_age[i],water_reading_valid(f->age_days)?
            life_color(water_filter_criterion(f->time_enabled,f->time_percent)):MUTED);
        lv_label_set_text(filter_state[i],used);
        color(filter_state[i],life_color(s));
        lv_bar_set_value(filter_bar[i],bar_percent(percent),LV_ANIM_OFF);
        lv_obj_set_style_bg_color(filter_bar[i],lv_color_hex(life_color(s)),LV_PART_INDICATOR);
        filter_details(i,f,litres,days,d->simulated);
    }
    const bool muted=next==WATER_ISOLATED || next==WATER_CONFLICT;
    for(unsigned i=METER;i<NODES;i++){
        color(node_titles[i],muted?0xC0C0C0:TEXT);
        if(muted && !(next==WATER_CONFLICT && i==HOUSE))color(node_states[i],0xACACAC);
    }
    if(partial)lv_obj_remove_flag(filter_legend,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(filter_legend,LV_OBJ_FLAG_HIDDEN);
    /* Keep the scroll position while unrelated meter and leak readings change. */
    if(history && history->valid && history_snapshot.valid &&
       history->count==history_snapshot.count && history->mask==history_snapshot.mask &&
       !memcmp(history->rows,history_snapshot.rows,sizeof history->rows))return;
    history_snapshot=history?*history:(product_service_log_t){0};
    lv_obj_clean(log_list);
    if(history_snapshot.valid){
        for(unsigned i=0;i<history_snapshot.count && i<6;i++)history_row(history_snapshot.rows[i]);
        if(!history_snapshot.count)
            line(log_list,(!service_port || history_snapshot.mask)?"No service records":"Log unavailable",MUTED);
    }else if(!d->services||!d->service_count)
        line(log_list,history?"Log unavailable":"No service records",MUTED);
    else for(size_t i=0;i<d->service_count;i++){
        lv_obj_t *row=service_row(BLUE);
        const water_service_t *s=&d->services[i];
        lv_label_set_long_mode(line(row,s->description?s->description:"Unknown service",TEXT),LV_LABEL_LONG_WRAP);
        lv_obj_t *date=line(row,s->date?s->date:"Unknown date",MUTED);
        lv_obj_set_style_text_font(date,&lv_font_montserrat_14,0);
    }
}

#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
#define V(x) {WATER_VALID,(x)}
static const water_leak_t normal_leaks[]={
    {"Utility",WATER_DRY},{"Kitchen",WATER_DRY},{"Garage",WATER_DRY},
    {"Bathroom",WATER_DRY},{"Laundry",WATER_DRY}
};
static const water_leak_t mixed_leaks[]={
    {"Utility",WATER_DRY},{"Kitchen",WATER_DRY},{"Garage",WATER_LEAK_UNKNOWN},
    {"Bathroom",WATER_DRY},{"Laundry",WATER_WET}
};
static const water_service_t history[]={
    {"2026-10-12","Filter 2 replaced"},{"2026-09-04","Filter 1 replaced"}
};
static void bench(unsigned scenario)
{
    water_display_data_t d={.simulated=true};
    if(scenario!=2){
        d.flow_lpm=(water_reading_t)V(scenario==0?4.8:0);
        d.total_m3=(water_reading_t)V(125.62);
        d.month_m3=(water_reading_t)V(3.21);
        d.valve=scenario==0?WATER_VALVE_OPEN:scenario==3?WATER_VALVE_CLOSED:WATER_VALVE_COMMAND_CLOSED;
        d.softener_status="Available";
        d.leaks=scenario==0?normal_leaks:mixed_leaks;
        d.leak_count=5;
        d.services=history;d.service_count=2;
        static const double percentages[]={42,80,96};
        for(unsigned i=0;i<3;i++){
            d.filters[i]=(water_filter_t){.cartridge="Sample cartridge",
                .last_service="2026-09-04",.volume_enabled=true,.time_enabled=true,
                .volume_percent=V(percentages[i]),
                .time_percent=V(35),.volume_limit_l=V(5000),.age_days=V(63),
                .age_limit_days=V(180)};
            d.filters[i].volume_l=(water_reading_t)V(d.filters[i].volume_percent.value*50);
        }
        if(scenario==1)d.filters[0].time_percent.state=WATER_STALE;
    }
    water_overview_render(&d);
    protection=scenario==2?GMR_PROTECTION_UNKNOWN:scenario==3?GMR_PROTECTION_ARMED:GMR_PROTECTION_DISARMED;
    color(node_states[VALVE],valve_color());
    lv_obj_invalidate(pipeline);
}
#undef V
static void cycle(lv_event_t *e)
{
    (void)e;
    static unsigned scenario;
    product_ui_note_input();
    bench(++scenario%4);
}
#endif


void water_overview_create(lv_obj_t *parent)
{
    overview=box(parent,BG,LV_FLEX_FLOW_COLUMN,0,4);
    lv_obj_set_width(overview,lv_pct(100));
    lv_obj_set_flex_grow(overview,1);
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
    lv_obj_t *top=box(overview,BG,LV_FLEX_FLOW_ROW,1,4);
    lv_obj_set_size(top,lv_pct(100),28);
    lv_obj_set_flex_grow(label(top,"SIMULATION - NOT LIVE",YELLOW),1);
    lv_obj_t *next=button(top,"Next case",cycle,NULL);
    lv_obj_set_size(next,115,26);
#endif
    pipeline=box(overview,CARD,LV_FLEX_FLOW_ROW,0,0);
    lv_obj_set_size(pipeline,lv_pct(100),PIPELINE_HEIGHT);
    lv_obj_add_event_cb(pipeline,draw_pipeline,LV_EVENT_DRAW_MAIN,NULL);
    flow_timer=lv_timer_create(move_water,80,NULL);
    if(flow_timer)lv_timer_pause(flow_timer);
    for(unsigned i=0;i<NODES;i++){
        lv_obj_t *b=box(pipeline,CARD,LV_FLEX_FLOW_COLUMN,5,0);
        lv_obj_set_style_bg_opa(b,LV_OPA_TRANSP,0);
        lv_obj_set_width(b,0);
        lv_obj_set_flex_grow(b,1);
        lv_obj_set_height(b,lv_pct(100));
        lv_obj_set_flex_align(b,LV_FLEX_ALIGN_SPACE_BETWEEN,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
        lv_obj_add_flag(b,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b,select_node,LV_EVENT_CLICKED,&node_ids[i]);
        lv_obj_t *title=node_titles[i]=line(b,names[i],TEXT);
        lv_obj_set_style_text_align(title,LV_TEXT_ALIGN_CENTER,0);
        lv_obj_set_style_text_font(title,&lv_font_montserrat_14,0);
        if(i>=FILTER_1 && i<=FILTER_3){
            lv_obj_set_style_text_font(title,&water_type_font,0);
            lv_label_set_long_mode(title,LV_LABEL_LONG_WRAP);
            filter_titles[i-FILTER_1]=title;
        }
        node_states[i]=label(b,"",MUTED);
        lv_obj_set_width(node_states[i],lv_pct(100));
        lv_label_set_long_mode(node_states[i],LV_LABEL_LONG_CLIP);
        lv_obj_set_style_text_align(node_states[i],LV_TEXT_ALIGN_CENTER,0);
        lv_obj_set_style_text_font(node_states[i],&lv_font_montserrat_12,0);
        lv_obj_set_height(node_states[i],18);
    }
    lv_obj_t *metrics=box(overview,HEADER,LV_FLEX_FLOW_ROW,5,4);
    lv_obj_set_size(metrics,lv_pct(100),52);
    static const char *const metric_names[]={"Flow","Meter total","Today","This month","This year"};
    for(unsigned i=0;i<5;i++){
        lv_obj_t *item=box(metrics,HEADER,LV_FLEX_FLOW_COLUMN,0,1);
        lv_obj_set_width(item,0);lv_obj_set_flex_grow(item,1);
        lv_obj_set_height(item,lv_pct(100));
        label(item,metric_names[i],MUTED);
        metric[i]=label(item,"--",BLUE);
        lv_obj_set_width(metric[i],lv_pct(100));
        lv_label_set_long_mode(metric[i],LV_LABEL_LONG_CLIP);
        lv_obj_set_style_text_font(metric[i],&lv_font_montserrat_14,0);
    }
    lv_obj_t *lower=box(overview,BG,LV_FLEX_FLOW_ROW,0,4);
    lv_obj_set_width(lower,lv_pct(100));lv_obj_set_flex_grow(lower,1);
    lv_obj_t *panels[3];
    for(unsigned i=0;i<3;i++){
        panels[i]=box(lower,CARD,LV_FLEX_FLOW_COLUMN,6,4);
        lv_obj_set_width(panels[i],0);lv_obj_set_flex_grow(panels[i],i==1?5:3);
        lv_obj_set_height(panels[i],lv_pct(100));
    }
    lv_obj_set_style_pad_hor(panels[1],3,0);
    leak_title=line(panels[0],"Leak sensors",TEXT);leak_list=scroll_list(panels[0]);
    lv_obj_t *titles=box(panels[1],CARD,LV_FLEX_FLOW_ROW,0,0);
    lv_obj_set_size(titles,lv_pct(100),20);
    lv_obj_set_style_pad_right(titles,6,0);
    const char *const column_names[]={"Filter life","Volume","Age","Used"};
    for(unsigned j=0;j<4;j++){
        lv_obj_t *title=label(titles,column_names[j],j?MUTED:TEXT);
        if(!j)lv_obj_set_flex_grow(title,1);
        else{
            lv_obj_set_width(title,filter_widths[j-1]);
            lv_obj_set_style_text_font(title,&lv_font_montserrat_14,0);
            lv_obj_set_style_text_align(title,LV_TEXT_ALIGN_RIGHT,0);
        }
    }
    for(unsigned i=0;i<3;i++){
        lv_obj_t *item=filter_card[i]=box(panels[1],CARD,LV_FLEX_FLOW_ROW,0,5);
        lv_obj_set_width(item,lv_pct(100));
        lv_obj_set_height(item,0);
        lv_obj_set_flex_grow(item,1);
        lv_obj_set_style_pad_right(item,5,0);
        lv_obj_set_style_border_width(item,1,0);
        lv_obj_add_flag(item,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(item,select_node,LV_EVENT_CLICKED,&node_ids[FILTER_1+i]);
        lv_obj_t *badge=filter_number[i]=box(item,CARD,LV_FLEX_FLOW_COLUMN,0,0);
        lv_obj_set_size(badge,23,lv_pct(100));
        lv_obj_set_flex_align(badge,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
        lv_obj_remove_flag(badge,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_t *digit=label(badge,"",TEXT);
        lv_label_set_text_fmt(digit,"%u",i+1);
        lv_obj_set_style_text_font(digit,&lv_font_montserrat_18,0);
        lv_obj_t *body=box(item,CARD,LV_FLEX_FLOW_COLUMN,0,5);
        lv_obj_set_size(body,0,lv_pct(100));
        lv_obj_set_flex_grow(body,1);
        lv_obj_set_style_bg_opa(body,LV_OPA_TRANSP,0);
        lv_obj_set_flex_align(body,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_START);
        lv_obj_remove_flag(body,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_t *row=box(body,CARD,LV_FLEX_FLOW_ROW,0,0);
        lv_obj_set_style_bg_opa(row,LV_OPA_TRANSP,0);
        lv_obj_set_flex_align(row,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
        lv_obj_set_size(row,lv_pct(100),20);
        lv_obj_remove_flag(row,LV_OBJ_FLAG_CLICKABLE);
        filter_id[i]=label(row,"",TEXT);
        lv_obj_set_width(filter_id[i],0);
        lv_obj_set_height(filter_id[i],18);
        lv_obj_set_flex_grow(filter_id[i],1);
        lv_obj_set_style_text_font(filter_id[i],&lv_font_montserrat_14,0);
        lv_label_set_long_mode(filter_id[i],LV_LABEL_LONG_DOT);
        filter_volume[i]=label(row,"",TEXT);
        filter_age[i]=label(row,"",TEXT);
        filter_state[i]=label(row,"",MUTED);
        lv_obj_t *cells[]={filter_volume[i],filter_age[i],filter_state[i]};
        for(unsigned j=0;j<3;j++){
            lv_obj_set_width(cells[j],filter_widths[j]);
            lv_obj_set_style_text_font(cells[j],&lv_font_montserrat_14,0);
            lv_obj_set_style_text_align(cells[j],LV_TEXT_ALIGN_RIGHT,0);
            lv_label_set_long_mode(cells[j],LV_LABEL_LONG_SCROLL_CIRCULAR);
        }
        filter_bar[i]=lv_bar_create(body);
        lv_obj_set_size(filter_bar[i],lv_pct(100),5);
        lv_obj_set_style_bg_color(filter_bar[i],lv_color_hex(BORDER),LV_PART_MAIN);
        lv_obj_set_style_bg_opa(filter_bar[i],LV_OPA_COVER,LV_PART_MAIN);
        lv_bar_set_range(filter_bar[i],0,100);
        lv_obj_remove_flag(filter_bar[i],LV_OBJ_FLAG_CLICKABLE);
    }
    filter_legend=label(panels[1],"* Incomplete data",MUTED);
    lv_obj_set_style_text_font(filter_legend,&lv_font_montserrat_12,0);
    line(panels[2],"Maintenance log",TEXT);log_list=scroll_list(panels[2]);
    hmi_popup_create(&popup,parent,&water_detail_font,product_ui_note_input);
    popup.on_close=end_hold;
    holding=pulsing=false;
    ring_origin=hold_progress=0;
    hold_panel=hold_button=hold_hint=hold_caption=NULL;
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
    bench(0);
#else
    water_overview_render(NULL);
#endif
}

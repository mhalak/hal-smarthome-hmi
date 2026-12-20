#include "water_overview.h"
#include "water_hold.h"
#include "hmi_popup.h"
#include "water_unit_font.h"
#include "product_ui.h"
#include "water_home.inc"
#include "sdkconfig.h"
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
static lv_obj_t *overview,*node_states[NODES];
static hmi_popup_t popup;
static gmr_softener_t softener;
static water_valve_t valve;
static gmr_relay_t relay_state;
static water_leak_state_t leak_state;
static lv_obj_t *metric[5],*leak_title,*leak_list,*filter_state[3],*filter_bar[3],*log_list;
static lv_obj_t *filter_id[3],*filter_volume[3],*filter_age[3],*filter_legend;
/* One sheet shared by all three filters. The source snapshot expires after render. */
typedef struct {
    char model[24],price[20],date[16];
    char usage[2][56],remaining[2][24];
    water_reading_t ratio[2];
    bool estimate,missing_volume,simulated;
} filter_info_t;
static filter_info_t filter_info[3];
static void update_details(void);
static unsigned node_ids[NODES]={REGULATOR,VALVE,METER,FILTER_1,FILTER_2,FILTER_3,SOFTENER,HOUSE};

/* All coordinates are relative to the pipe centre at one touch target.
 * The illustrated hardware is static. Only measured flow enables arrows. */
enum { PIPE=0x538BA8, EDGE=0x91D8F5, STEEL=0x355D75, INK=0x122334,
       PIPELINE_HEIGHT=144 };
static lv_obj_t *pipeline;
static water_path_t path_state;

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
    part(p,-13,-37,27,10,3,BLUE);
    for(int x=-8;x<=8;x+=4)part(p,x,-35,2,6,1,EDGE);
    part(p,-6,-27,13,5,1,PIPE);
    part(p,-16,-23,33,21,5,EDGE);
    part(p,-13,-21,27,16,3,INK);
    for(int y=-18;y<=-10;y+=4)stroke(p,-7,y,7,y-2,2,EDGE);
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
    part(p,-5,-26,11,26,2,PIPE);
    part(p,-21,-32,43,9,4,BLUE);
    part(p,-18,-30,37,2,1,EDGE);
    part(p,-22,-12,45,25,5,EDGE);
    part(p,-20,-10,41,21,4,STEEL);
    for(int side=-1;side<=1;side+=2){
        coupling(p,side*26);
        stroke(p,side*14,-7,0,0,3,TEXT);
        stroke(p,side*14,7,0,0,3,TEXT);
        stroke(p,side*14,-7,side*14,7,3,TEXT);
    }
    part(p,-5,13,11,5,1,PIPE);
}

static void meter_icon(drawing_t p)
{
    part(p,-29,-31,59,63,30,PIPE);
    part(p,-26,-28,53,57,27,EDGE);
    part(p,-24,-26,49,53,25,INK);
    for(int i=-2;i<=2;i++){
        int y=-20+3*i*i;
        stroke(p,i*9,y,i*7,y+4,2,EDGE);
    }
    /* An uncalibrated dial pictogram, never a numeric meter reading. */
    stroke(p,0,2,11,-10,3,BLUE);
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
    for(int x=-8;x<=8;x+=4)part(p,x-1,8,2,28,1,EDGE);
    part(p,-23,-10,47,15,3,BLUE);
    part(p,-21,-9,43,3,1,EDGE);
    part(p,-19,3,39,4,1,PIPE);
    for(int i=0;i<=(int)index;i++)
        part(p,8*i-4*(int)index-2,-19,5,5,2,EDGE);
}

static void softener_icon(drawing_t p)
{
    part(p,-20,-17,41,62,12,PIPE);
    part(p,-17,-15,35,57,10,STEEL);
    part(p,-12,-12,4,49,2,EDGE);
    part(p,-8,-24,17,9,2,STEEL);
    part(p,-19,-37,39,15,4,EDGE);
    part(p,-15,-34,19,9,2,INK);
    part(p,9,-32,6,6,3,STEEL);
    for(int i=0;i<3;i++)
        stroke(p,-3,14+i*6,11,14+i*6,2,EDGE);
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
    if(path_state==WATER_FLOWING)part(p,start+1,-2,end-start-1,6,2,BLUE);
}

static void draw_pipeline(lv_event_t *e)
{
    lv_obj_t *row=lv_event_get_target(e);
    lv_area_t bounds;
    lv_obj_get_coords(row,&bounds);
    int w=lv_area_get_width(&bounds);
    drawing_t p={lv_event_get_layer(e),bounds.x1,bounds.y1+64,false};
    const int split=(2*VALVE+1)*w/(2*NODES);
    const bool closed=path_state==WATER_ISOLATED;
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
        if(i+1<NODES){
            p.x=bounds.x1+(int)(i+1)*w/NODES;
            p.muted=closed&&i>=VALVE;
            if(path_state==WATER_FLOWING){
                stroke(p,-3,-5,3,0,3,TEXT);
                stroke(p,-3,5,3,0,3,TEXT);
            }else coupling(p,0);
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
    case WATER_FILTER_OVERDUE:return RED;
    default:return MUTED;
    }
}
static water_submit_t submit_button;
static water_hold_t gesture;
static bool button_available, gesture_failed;

void product_ui_bind_water_button(bool (*submit)(uint32_t))
{
    submit_button=submit;
}

static void button_caption(void)
{
    if(gesture.active){
        lv_label_set_text_fmt(popup.action,"Hold %u%%",(unsigned)(gesture.last_sent*100/5200));
    }else{
        lv_label_set_text(popup.action,gesture_failed?"Retry Disarm":
                          gesture.sent?"Request queued":"Hold to Disarm");
    }
}

static void disarm_touch(lv_event_t *event)
{
    if(selected!=VALVE || !hmi_popup_visible(&popup) || !button_available){
        water_hold_cancel(&gesture);
        return;
    }
    const lv_event_code_t code=lv_event_get_code(event);
    if(code==LV_EVENT_PRESSED){
        product_ui_note_input();
        gesture_failed=!water_hold_begin(&gesture,lv_tick_get(),submit_button);
    }else if(code==LV_EVENT_PRESSING && gesture.active){
        uint32_t previous=gesture.last_sent;
        water_hold_step(&gesture,lv_tick_get(),submit_button);
        if(gesture.active && previous==gesture.last_sent)return;
        gesture_failed=!gesture.active && !gesture.sent;
        product_ui_note_input();
    }else if((code==LV_EVENT_RELEASED || code==LV_EVENT_PRESS_LOST) && gesture.active){
        water_hold_cancel(&gesture);
    }else return;
    button_caption();
}

void water_overview_close_details(void)
{
    water_hold_cancel(&gesture);
    gesture_failed=false;
    hmi_popup_close(&popup);
}
static void select_node(lv_event_t *e)
{
    selected=*(unsigned *)lv_event_get_user_data(e);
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
static water_reading_t reading(const gmr_water_t *w,unsigned bit,double value)
{
    return (water_reading_t){w->state==GMR_WATER_LIVE && (w->valid&bit)?WATER_VALID:WATER_MISSING,value};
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
    softener=w->state==GMR_WATER_LIVE?w->softener:(gmr_softener_t){0};
    lv_obj_t *node=node_states[SOFTENER];
    char salt[24];
    soft_value(salt,softener.valid&GMR_SOFT_SALT,softener.salt_pct,"%");
    if(w->state==GMR_WATER_STALE)lv_label_set_text(node,"STALE");
    else lv_label_set_text_fmt(node,"SALT %s",salt);
    color(node,softener.valid&GMR_SOFT_SALT?(softener.salt_pct==0?RED:BLUE):YELLOW);
}

static void render_overview(const water_display_data_t *d);

void water_overview_snapshot(const gmr_water_t *w)
{
    if(!overview||!w)return;
    const bool live=w->state==GMR_WATER_LIVE;
    const water_leak_t leak={"Mechanical room",!live?WATER_LEAK_UNKNOWN:
        w->leak==GMR_WATER_WET?WATER_WET:w->leak==GMR_WATER_DRY?WATER_DRY:WATER_LEAK_UNKNOWN};
    water_display_data_t data={
        .valve=!live?WATER_VALVE_UNKNOWN:w->position==GMR_VALVE_CLOSED?WATER_VALVE_CLOSED:
            w->position==GMR_VALVE_OPEN?WATER_VALVE_OPEN:WATER_VALVE_UNKNOWN,
        .flow_lpm=reading(w,GMR_WATER_FLOW,w->flow_lpm),
        .total_m3=reading(w,GMR_WATER_TOTAL,w->total_m3),
        .today_m3=reading(w,GMR_WATER_DAY,w->today_m3),
        .month_m3=reading(w,GMR_WATER_MONTH,w->month_m3),
        .year_m3=reading(w,GMR_WATER_YEAR,w->year_m3),
        .leaks=&leak,.leak_count=1};
    if(live)for(unsigned i=0;i<3;i++){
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
    button_available=live && w->relay==GMR_RELAY_OFF && leak.state==WATER_DRY &&
                     water_reading_valid(data.flow_lpm) && data.flow_lpm.value==0;
    if(!button_available){
        water_hold_cancel(&gesture);
        gesture_failed=false;
    }
    render_overview(&data);
    relay_state=live?w->relay:GMR_RELAY_UNKNOWN;
    show_softener(w);
    const char *relay=!live?"UNKNOWN":w->relay==GMR_RELAY_ON?"RELAY ON":
        w->relay==GMR_RELAY_OFF?"RELAY OFF":"UNKNOWN";
    if(!water_valve_feedback(data.valve)){
        lv_label_set_text(node_states[VALVE],relay);
        color(node_states[VALVE],live && w->relay!=GMR_RELAY_UNKNOWN?BLUE:YELLOW);
    }
    if(!live){
        lv_label_set_text(node_states[METER],w->state==GMR_WATER_STALE?"STALE":
            w->state==GMR_WATER_INVALID?"NO DATA":"WAITING");
        color(node_states[METER],YELLOW);
    }
    if(hmi_popup_visible(&popup))update_details();
}

static int bar_percent(double used)
{
    return used<0?0:used>=100?100:(int)used;
}

/* Keep the visible percentage on the same side of each threshold as the colour. */
static void used_text(char *out,size_t size,double p,bool partial)
{
    if(p<0)snprintf(out,size,"--");
    else snprintf(out,size,"%.1f%%%s",floor(p*10.0)/10.0,partial?"*":"");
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
    if(info->missing_volume)
        r[7]=(hmi_popup_row_t){.kind=HMI_POPUP_NOTE,.value="Filtered volume unavailable."};
}

static void softener_rows(hmi_popup_config_t *cfg,char values[5][24])
{
    const gmr_softener_t *s=&softener;
    soft_value(values[0],s->valid&GMR_SOFT_AVAILABLE,s->available_l," L");
    soft_value(values[1],s->valid&GMR_SOFT_FLOW,s->flow_lpm," L/min");
    soft_value(values[2],s->valid&GMR_SOFT_DAYS,s->regen_days," d");
    soft_value(values[3],s->valid&GMR_SOFT_ADDED,s->added_kg," kg");
    soft_value(values[4],s->valid&GMR_SOFT_REFILL,s->refill_days," d ago");
    cfg->disabled_action="Add 20 kg salt";
    cfg->footer_hint="HA events not linked";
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
}

static void update_details(void)
{
    char title[48],values[5][24];
    hmi_popup_config_t cfg={
        .title=names[selected],.status=lv_label_get_text(node_states[selected]),
        .status_color=lv_color_to_u32(lv_obj_get_style_text_color(node_states[selected],0))&0xFFFFFF};
    if(leak_state!=WATER_DRY){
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
        break;
    }
    case SOFTENER:
        softener_rows(&cfg,values);
        break;
    case REGULATOR:
        cfg.name_width=184;
        r[0]=(hmi_popup_row_t){.kind=HMI_POPUP_FIELD,.name="Manual setting",.value=SETTING_DETAIL};
        r[1]=(hmi_popup_row_t){.kind=HMI_POPUP_FIELD,.name="Live pressure",.value="Unavailable"};
        r[2]=(hmi_popup_row_t){.kind=HMI_POPUP_NOTE,.value="Adjusted by hand before the main valve."};
        break;
    case VALVE:
        if(submit_button){
            cfg.disabled_action="Hold to Disarm";
            cfg.footer_hint=button_available?"Hold 5 s. Check relay feedback.":
                "Requires relay OFF, dry and zero flow";
        }
        cfg.name_width=184;
        r[0]=(hmi_popup_row_t){.kind=HMI_POPUP_FIELD,.name="Main valve relay",
            .value=relay_state==GMR_RELAY_ON?"ON":relay_state==GMR_RELAY_OFF?"OFF":"UNKNOWN"};
        r[1]=(hmi_popup_row_t){.kind=HMI_POPUP_FIELD,.name="Physical position",
            .value=water_valve_feedback(valve)?valve_text(valve):"UNKNOWN"};
        r[2]=(hmi_popup_row_t){.kind=HMI_POPUP_NOTE,
            .value=path_state==WATER_CONFLICT?"Flow detected with valve closed.":
                "Relay state alone does not confirm valve position.",
            .color=path_state==WATER_CONFLICT?RED:MUTED};
        break;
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
    lv_obj_t *action=lv_obj_get_parent(popup.action);
    if(selected==VALVE && submit_button && button_available){
        lv_obj_remove_state(action,LV_STATE_DISABLED);
        lv_obj_set_style_bg_color(action,lv_color_hex(0x146B59),0);
        if(gesture_failed)lv_label_set_text(popup.hint,"Check MQTT and time sync");
        button_caption();
    }else{
        lv_obj_add_state(action,LV_STATE_DISABLED);
        lv_obj_set_style_bg_color(action,lv_color_hex(BORDER),0);
    }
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
    info->simulated=simulated;
    info->estimate=water_reading_valid(water_remaining(f->volume_l,f->volume_limit_l)) &&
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
        if(water_reading_valid(left))
            snprintf(info->remaining[i],sizeof info->remaining[i],i?"%.0f days":"%.1f L",left.value);
        else strcpy(info->remaining[i],"--");
    }
}

void water_overview_render(const water_display_data_t *d)
{
    if(!overview)return;
    relay_state=GMR_RELAY_UNKNOWN;
    softener=(gmr_softener_t){0};
    render_overview(d);
    if(hmi_popup_visible(&popup))update_details();
}

static void render_overview(const water_display_data_t *d)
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
    const water_path_t next=water_path(d->valve,d->flow_lpm);
    if(path_state!=next){
        path_state=next;
        lv_obj_invalidate(pipeline);
    }
    lv_label_set_text(metric[0],flow);
    lv_label_set_text(metric[1],total);
    lv_label_set_text(metric[2],today);
    lv_label_set_text(metric[3],month);
    lv_label_set_text(metric[4],year);
    lv_label_set_text(node_states[REGULATOR],SETTING_TEXT);
    color(node_states[REGULATOR],EDGE);
    valve=d->valve;
    lv_label_set_text(node_states[VALVE],water_valve_feedback(d->valve)?
        (d->valve==WATER_VALVE_OPEN?"OPEN":"CLOSED"):
        d->valve==WATER_VALVE_COMMAND_OPEN||d->valve==WATER_VALVE_COMMAND_CLOSED?"CMD ONLY":"UNKNOWN");
    color(node_states[VALVE],next==WATER_CONFLICT?RED:water_valve_feedback(d->valve)?BLUE:YELLOW);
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
    else for(size_t i=0;i<d->leak_count;i++){
        lv_obj_t *l=line(leak_list,"",leak_color(d->leaks[i].state));
        lv_label_set_text_fmt(l,"%s: %s",d->leaks[i].name?d->leaks[i].name:"Unnamed",leak_text(d->leaks[i].state));
    }

    bool partial=false;
    for(unsigned i=0;i<3;i++){
        const water_filter_t *f=&d->filters[i];
        set_filter_type(i,f->cartridge);
        const water_filter_state_t s=water_filter_state(f);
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
        lv_label_set_text_fmt(filter_volume[i],"%s L",litres);
        lv_label_set_text_fmt(filter_age[i],"%s d",days);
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
    if(partial)lv_obj_remove_flag(filter_legend,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(filter_legend,LV_OBJ_FLAG_HIDDEN);
    lv_obj_clean(log_list);
    if(!d->services||!d->service_count)line(log_list,"No service records",MUTED);
    else for(size_t i=0;i<d->service_count;i++){
        lv_obj_t *l=line(log_list,"",TEXT);
        lv_label_set_text_fmt(l,"%s\n%s",d->services[i].date?d->services[i].date:"Unknown date",
            d->services[i].description?d->services[i].description:"Unknown service");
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
    for(unsigned i=0;i<NODES;i++){
        lv_obj_t *b=box(pipeline,CARD,LV_FLEX_FLOW_COLUMN,5,0);
        lv_obj_set_style_bg_opa(b,LV_OPA_TRANSP,0);
        lv_obj_set_width(b,0);
        lv_obj_set_flex_grow(b,1);
        lv_obj_set_height(b,lv_pct(100));
        lv_obj_set_flex_align(b,LV_FLEX_ALIGN_SPACE_BETWEEN,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
        lv_obj_add_flag(b,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b,select_node,LV_EVENT_CLICKED,&node_ids[i]);
        lv_obj_t *title=line(b,names[i],TEXT);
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
    leak_title=line(panels[0],"Leak sensors",TEXT);leak_list=scroll_list(panels[0]);
    lv_obj_t *titles=box(panels[1],CARD,LV_FLEX_FLOW_ROW,0,0);
    lv_obj_set_size(titles,lv_pct(100),20);
    const char *const column_names[]={"Filter life","Volume","Age","Used"};
    for(unsigned j=0;j<4;j++){
        lv_obj_t *title=label(titles,column_names[j],j?MUTED:TEXT);
        if(!j)lv_obj_set_width(title,lv_pct(31));
        else{
            lv_obj_set_width(title,0);
            lv_obj_set_flex_grow(title,j==1?4:3);
            lv_obj_set_style_text_font(title,&lv_font_montserrat_14,0);
            lv_obj_set_style_text_align(title,LV_TEXT_ALIGN_RIGHT,0);
        }
    }
    for(unsigned i=0;i<3;i++){
        lv_obj_t *item=box(panels[1],CARD,LV_FLEX_FLOW_COLUMN,0,4);
        lv_obj_set_width(item,lv_pct(100));
        lv_obj_set_height(item,0);
        lv_obj_set_flex_grow(item,1);
        lv_obj_set_flex_align(item,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_START);
        lv_obj_add_flag(item,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(item,select_node,LV_EVENT_CLICKED,&node_ids[FILTER_1+i]);
        lv_obj_t *row=box(item,CARD,LV_FLEX_FLOW_ROW,0,0);
        lv_obj_set_size(row,lv_pct(100),20);
        lv_obj_remove_flag(row,LV_OBJ_FLAG_CLICKABLE);
        filter_id[i]=label(row,"",TEXT);
        lv_obj_set_width(filter_id[i],lv_pct(31));
        lv_obj_set_style_text_font(filter_id[i],&lv_font_montserrat_14,0);
        lv_label_set_long_mode(filter_id[i],LV_LABEL_LONG_DOT);
        filter_volume[i]=label(row,"",TEXT);
        filter_age[i]=label(row,"",TEXT);
        filter_state[i]=label(row,"",MUTED);
        lv_obj_t *cells[]={filter_volume[i],filter_age[i],filter_state[i]};
        for(unsigned j=0;j<3;j++){
            lv_obj_set_width(cells[j],0);
            lv_obj_set_style_text_font(cells[j],&lv_font_montserrat_14,0);
            lv_obj_set_flex_grow(cells[j],j==0?4:3);
            lv_obj_set_style_text_align(cells[j],LV_TEXT_ALIGN_RIGHT,0);
            lv_label_set_long_mode(cells[j],LV_LABEL_LONG_CLIP);
        }
        filter_bar[i]=lv_bar_create(item);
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
    if(submit_button){
        lv_obj_t *action=lv_obj_get_parent(popup.action);
        lv_obj_remove_flag(action,LV_OBJ_FLAG_PRESS_LOCK);
        lv_obj_add_event_cb(action,disarm_touch,LV_EVENT_ALL,NULL);
    }
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
    bench(0);
#else
    water_overview_render(NULL);
#endif
}

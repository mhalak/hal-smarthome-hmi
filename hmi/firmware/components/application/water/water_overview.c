#include "water_overview.h"
#include "product_ui.h"
#include "water_home.inc"
#include "sdkconfig.h"
#include <stdio.h>

enum { BG=0x10171F,CARD=0x151E28,HEADER=0x202B37,BORDER=0x344251,
       TEXT=0xEDF3F7,MUTED=0xA9BCCB,BLUE=0x49BDE9,GREEN=0x65D2A7,
       YELLOW=0xEDC35B,RED=0xF07878 };
enum { REGULATOR, VALVE, METER, FILTER_1, FILTER_2, FILTER_3, SOFTENER, HOUSE, NODES };
#define WATER_STRING_INNER(v) #v
#define WATER_STRING(v) WATER_STRING_INNER(v)
#ifdef HMI_WATER_SETPOINT_BAR
#define SETTING_TEXT "SET " WATER_STRING(HMI_WATER_SETPOINT_BAR) " bar"
#define SETTING_DETAIL "Manual setting: " WATER_STRING(HMI_WATER_SETPOINT_BAR) " bar"
#else
#define SETTING_TEXT "MANUAL"
#define SETTING_DETAIL "Manual setting unknown"
#endif
static const char *const names[NODES]={"Regulator","Valve","Meter","Filter 1","Filter 2","Filter 3","Softener","House"};
static unsigned selected;
static lv_obj_t *overview,*details,*node_states[NODES],*detail_title,*detail_labels[NODES];
static lv_obj_t *detail_body,*detail_alarm,*detail_status;
static lv_obj_t *metric[5],*alarm,*leak_list,*filter_state[3],*filter_bar[3],*log_list,*banner;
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
static void service_number(char *out,size_t size,water_reading_t r,const char *unit)
{
    if(water_reading_valid(r)&&r.value==floor(r.value))snprintf(out,size,"%.0f %s",r.value,unit);
    else number(out,size,r,unit);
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
    return s==WATER_FILTER_NORMAL?GREEN:
        s==WATER_FILTER_CRITICAL||s==WATER_FILTER_OVERDUE?RED:YELLOW;
}
static void refresh_summary(void)
{
    lv_obj_t *state=node_states[selected];
    lv_label_set_text(detail_status,lv_label_get_text(state));
    lv_obj_set_style_text_color(detail_status,lv_obj_get_style_text_color(state,0),0);
    lv_label_set_text(detail_alarm,lv_label_get_text(alarm));
    lv_obj_set_style_text_color(detail_alarm,lv_obj_get_style_text_color(alarm,0),0);
}

static void update_details(void)
{
    for(unsigned i=0;i<NODES;i++){
        if(i==selected)lv_obj_remove_flag(detail_labels[i],LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(detail_labels[i],LV_OBJ_FLAG_HIDDEN);
    }
    lv_label_set_text(detail_title,names[selected]);
    refresh_summary();
}
void water_overview_close_details(void)
{
    if(!details)return;
    lv_obj_add_flag(details,LV_OBJ_FLAG_HIDDEN);
}
static void back(lv_event_t *e)
{
    (void)e;
    water_overview_close_details();
    product_ui_note_input();
}
static void select_node(lv_event_t *e)
{
    selected=*(unsigned *)lv_event_get_user_data(e);
    update_details();
    lv_obj_remove_flag(details,LV_OBJ_FLAG_HIDDEN);
    lv_obj_scroll_to_y(detail_body,0,LV_ANIM_OFF);
    product_ui_note_input();
}
static lv_obj_t *button(lv_obj_t *p,const char *title,lv_event_cb_t cb,void *arg)
{
    lv_obj_t *b=lv_button_create(p);
    lv_obj_set_style_bg_color(b,lv_color_hex(HEADER),0);
    lv_obj_set_style_pad_all(b,4,0);
    lv_obj_center(label(b,title,TEXT));
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,arg);
    return b;
}
static lv_obj_t *scroll_list(lv_obj_t *parent)
{
    lv_obj_t *o=box(parent,CARD,LV_FLEX_FLOW_COLUMN,0,3);
    lv_obj_set_width(o,lv_pct(100));
    lv_obj_set_flex_grow(o,1);
    lv_obj_add_flag(o,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(o,LV_DIR_VER);
    return o;
}
static void create_details(lv_obj_t *parent)
{
    /* Float inside Water content so page navigation remains reachable. */
    details=box(parent,0x03090F,LV_FLEX_FLOW_COLUMN,0,0);
    lv_obj_add_flag(details,LV_OBJ_FLAG_FLOATING|LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(details,lv_pct(100),lv_pct(100));
    lv_obj_set_style_bg_opa(details,LV_OPA_60,0);
    lv_obj_set_flex_align(details,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    lv_obj_add_event_cb(details,back,LV_EVENT_CLICKED,NULL);

    lv_obj_t *card=box(details,CARD,LV_FLEX_FLOW_COLUMN,16,10);
    lv_obj_add_flag(card,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(card,510,308);
    lv_obj_set_style_radius(card,14,0);
    lv_obj_set_style_border_width(card,1,0);
    lv_obj_set_style_border_color(card,lv_color_hex(STEEL),0);

    lv_obj_t *head=box(card,CARD,LV_FLEX_FLOW_ROW,0,12);
    lv_obj_set_size(head,lv_pct(100),48);
    lv_obj_set_flex_align(head,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    detail_title=label(head,"",TEXT);
    lv_obj_set_style_text_font(detail_title,&lv_font_montserrat_22,0);
    detail_status=line(head,"",BLUE);
    lv_obj_set_width(detail_status,0);
    lv_obj_set_flex_grow(detail_status,1);
    lv_obj_t *close_button=button(head,"Close",back,NULL);
    lv_obj_set_size(close_button,108,48);
    lv_obj_set_style_shadow_width(close_button,0,0);
    lv_obj_set_style_bg_color(close_button,lv_color_hex(STEEL),0);

    detail_body=scroll_list(card);
    lv_obj_set_style_bg_color(detail_body,lv_color_hex(HEADER),0);
    lv_obj_set_style_pad_all(detail_body,12,0);
    for(unsigned i=0;i<NODES;i++){
        detail_labels[i]=label(detail_body,"Unknown",TEXT);
        lv_obj_set_width(detail_labels[i],lv_pct(100));
        lv_obj_set_style_text_line_space(detail_labels[i],5,0);
        lv_label_set_long_mode(detail_labels[i],LV_LABEL_LONG_WRAP);
        lv_obj_add_flag(detail_labels[i],LV_OBJ_FLAG_HIDDEN);
    }
    detail_alarm=line(card,"",YELLOW);
    lv_obj_set_style_text_font(detail_alarm,&lv_font_montserrat_14,0);
    water_overview_close_details();
}

static water_reading_t reading(const gmr_water_t *w,unsigned bit,double value)
{
    return (water_reading_t){w->state==GMR_WATER_LIVE && (w->valid&bit)?WATER_VALID:WATER_MISSING,value};
}

void water_overview_snapshot(const gmr_water_t *w)
{
    if(!overview||!w)return;
    const bool live=w->state==GMR_WATER_LIVE;
    const water_leak_t leak={"Mechanical room",!live?WATER_LEAK_UNKNOWN:
        w->leak==GMR_WATER_WET?WATER_WET:w->leak==GMR_WATER_DRY?WATER_DRY:WATER_LEAK_UNKNOWN};
    const water_display_data_t data={
        .valve=!live?WATER_VALVE_UNKNOWN:w->position==GMR_VALVE_CLOSED?WATER_VALVE_CLOSED:
            w->position==GMR_VALVE_OPEN?WATER_VALVE_OPEN:WATER_VALVE_UNKNOWN,
        .flow_lpm=reading(w,GMR_WATER_FLOW,w->flow_lpm),
        .total_m3=reading(w,GMR_WATER_TOTAL,w->total_m3),
        .today_m3=reading(w,GMR_WATER_DAY,w->today_m3),
        .month_m3=reading(w,GMR_WATER_MONTH,w->month_m3),
        .year_m3=reading(w,GMR_WATER_YEAR,w->year_m3),
        .leaks=&leak,.leak_count=1};
    water_overview_render(&data);
    const char *relay=!live?"UNKNOWN":w->relay==GMR_RELAY_ON?"RELAY ON":
        w->relay==GMR_RELAY_OFF?"RELAY OFF":"UNKNOWN";
    if(!water_valve_feedback(data.valve)){
        lv_label_set_text(node_states[VALVE],relay);
        color(node_states[VALVE],live && w->relay!=GMR_RELAY_UNKNOWN?BLUE:YELLOW);
    }
    lv_label_set_text_fmt(detail_labels[VALVE],
        "Main valve relay: %s\nPhysical position: %s\nRead only.",relay,valve_text(data.valve));
    lv_label_set_text(banner,live?"Water supply  /  Live MQTT     -     Tap a component for details":
        w->state==GMR_WATER_STALE?"Water supply  /  STALE - no update for 30 s":
        w->state==GMR_WATER_INVALID?"Water supply  /  Data unavailable":"Water supply  /  Waiting for data");
    color(banner,live?MUTED:YELLOW);
    if(selected==VALVE&&!lv_obj_has_flag(details,LV_OBJ_FLAG_HIDDEN))refresh_summary();
}

void water_overview_render(const water_display_data_t *d)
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
    lv_label_set_text(banner,d->simulated?"SIMULATION - NOT LIVE":
        "Water supply  /  Read only     -     Tap a component for details");
    color(banner,d->simulated?YELLOW:MUTED);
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
    lv_label_set_text(detail_labels[REGULATOR],"Pressure regulator\n" SETTING_DETAIL
        "\n\nAdjusted by hand before the main valve.\nLive pressure is unavailable.");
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
    lv_label_set_text_fmt(detail_labels[VALVE],"Main valve: %s\nPhysical feedback: %s\nNo valve control from this view.",
        valve_text(d->valve),water_valve_feedback(d->valve)?"Available":"Not available");
    lv_label_set_text_fmt(detail_labels[METER],"Current flow: %s\nCumulative meter: %s\nToday: %s\nMonth: %s\nYear: %s\nInitial periods may be partial.",flow,total,today,month,year);
    lv_label_set_text_fmt(detail_labels[SOFTENER],"Softener: %s\nNo salt measurement or refill recording configured.",
        d->softener_status?d->softener_status:"UNKNOWN");
    lv_label_set_text_fmt(detail_labels[HOUSE],"Flow: %s\nMonth: %s",flow,month);

    const water_leak_state_t ls=water_leak_summary(d->leaks,d->leak_count);
    size_t wet=0,unknown=0;
    for(size_t i=0;d->leaks&&i<d->leak_count;i++){
        if(d->leaks[i].state==WATER_WET)wet++;
        else if(d->leaks[i].state!=WATER_DRY)unknown++;
    }
    if(!d->leaks||!d->leak_count)lv_label_set_text(alarm,"LEAKS: UNKNOWN");
    else lv_label_set_text_fmt(alarm,"LEAKS: %s  |  Wet %u  Unknown %u",leak_text(ls),(unsigned)wet,(unsigned)unknown);
    color(alarm,leak_color(ls));
    lv_obj_clean(leak_list);
    if(!d->leaks||!d->leak_count)line(leak_list,"No sensor data",MUTED);
    else for(size_t i=0;i<d->leak_count;i++){
        lv_obj_t *l=line(leak_list,"",leak_color(d->leaks[i].state));
        lv_label_set_text_fmt(l,"%s: %s",d->leaks[i].name?d->leaks[i].name:"Unnamed",leak_text(d->leaks[i].state));
    }

    for(unsigned i=0;i<3;i++){
        const water_filter_t *f=&d->filters[i];
        const water_filter_state_t s=water_filter_state(f);
        const double percent=water_filter_percent(f);
        lv_label_set_text(node_states[FILTER_1+i],life_text(s));
        color(node_states[FILTER_1+i],life_color(s));
        if(percent>=0){
            char text[64];
            snprintf(text,sizeof text,"F%u  %.1f%% %s%s",i+1,percent,life_text(s),
                water_filter_incomplete(f)?"*":"");
            lv_label_set_text(filter_state[i],text);
        }else lv_label_set_text_fmt(filter_state[i],"F%u  UNKNOWN",i+1);
        color(filter_state[i],life_color(s));
        lv_bar_set_value(filter_bar[i],percent<0?0:percent>100?100:(int32_t)percent,LV_ANIM_OFF);
        lv_obj_set_style_bg_color(filter_bar[i],lv_color_hex(life_color(s)),LV_PART_INDICATOR);
        char volume[40],vlimit[40],age[40],alimit[40];
        service_number(volume,sizeof volume,f->volume_l,"L");
        service_number(vlimit,sizeof vlimit,f->volume_limit_l,"L");
        service_number(age,sizeof age,f->age_days,"days");
        service_number(alimit,sizeof alimit,f->age_limit_days,"days");
        char usage[48]="Unknown";
        if(percent>=0)snprintf(usage,sizeof usage,"%.1f%% used%s",percent,
            water_filter_incomplete(f)?" (incomplete)":"");
        lv_label_set_text_fmt(detail_labels[FILTER_1+i],
            "Cartridge: %s\nLast replacement: %s\nFilter life: %s\nVolume: %s / %s\nAge: %s / %s\nService recording not configured.",
            f->cartridge?f->cartridge:"Unknown",f->last_service?f->last_service:"Unknown",
            usage,
            f->volume_enabled?volume:"Disabled",f->volume_enabled?vlimit:"--",
            f->time_enabled?age:"Disabled",f->time_enabled?alimit:"--");
    }
    if(!lv_obj_has_flag(details,LV_OBJ_FLAG_HIDDEN))refresh_summary();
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
    lv_obj_t *top=box(overview,BG,LV_FLEX_FLOW_ROW,1,4);
    lv_obj_set_size(top,lv_pct(100),28);
    banner=label(top,"",MUTED);
    lv_obj_set_flex_grow(banner,1);
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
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
    alarm=line(overview,"LEAKS: UNKNOWN",YELLOW);
    lv_obj_t *lower=box(overview,BG,LV_FLEX_FLOW_ROW,0,4);
    lv_obj_set_width(lower,lv_pct(100));lv_obj_set_flex_grow(lower,1);
    lv_obj_t *panels[3];
    for(unsigned i=0;i<3;i++){
        panels[i]=box(lower,CARD,LV_FLEX_FLOW_COLUMN,6,4);
        lv_obj_set_width(panels[i],0);lv_obj_set_flex_grow(panels[i],1);
        lv_obj_set_height(panels[i],lv_pct(100));
    }
    line(panels[0],"Leak sensors",TEXT);leak_list=scroll_list(panels[0]);
    line(panels[1],"Filter life (* incomplete)",TEXT);
    for(unsigned i=0;i<3;i++){
        lv_obj_t *item=box(panels[1],CARD,LV_FLEX_FLOW_COLUMN,0,1);
        lv_obj_set_width(item,lv_pct(100));
        lv_obj_set_height(item,32);
        lv_obj_add_flag(item,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(item,select_node,LV_EVENT_CLICKED,&node_ids[FILTER_1+i]);
        filter_state[i]=label(item,"",MUTED);
        lv_obj_set_width(filter_state[i],lv_pct(100));
        lv_label_set_long_mode(filter_state[i],LV_LABEL_LONG_CLIP);
        filter_bar[i]=lv_bar_create(item);
        lv_obj_set_size(filter_bar[i],lv_pct(100),5);
        lv_obj_set_style_bg_color(filter_bar[i],lv_color_hex(BORDER),LV_PART_MAIN);
        lv_obj_set_style_bg_opa(filter_bar[i],LV_OPA_COVER,LV_PART_MAIN);
        lv_bar_set_range(filter_bar[i],0,100);
    }
    line(panels[2],"Maintenance log",TEXT);log_list=scroll_list(panels[2]);
    create_details(parent);
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
    bench(0);
#else
    water_overview_render(NULL);
#endif
}

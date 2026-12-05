#include "water_overview.h"
#include "product_ui.h"
#include "sdkconfig.h"
#include <stdio.h>

enum { BG=0x10171F,CARD=0x151E28,HEADER=0x202B37,BORDER=0x344251,
       TEXT=0xEDF3F7,MUTED=0xA9BCCB,BLUE=0x49BDE9,GREEN=0x65D2A7,
       YELLOW=0xEDC35B,RED=0xF07878,NODES=7 };
static const char *const names[NODES]={"Valve","Meter","Filter 1","Filter 2","Filter 3","Softener","House"};
static unsigned selected;
static lv_obj_t *overview,*details,*node_states[NODES],*detail_title,*detail_labels[NODES],*flow_links[NODES-1];
static lv_obj_t *metric[3],*alarm,*leak_list,*filter_state[3],*filter_bar[3],*log_list,*banner;
static unsigned node_ids[NODES]={0,1,2,3,4,5,6};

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
    if(water_reading_valid(r))snprintf(out,size,"%.2f %s",r.value,unit);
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
    return s==WATER_FILTER_NORMAL?GREEN:
        s==WATER_FILTER_CRITICAL||s==WATER_FILTER_OVERDUE?RED:YELLOW;
}
static void update_details(void)
{
    for(unsigned i=0;i<NODES;i++){
        if(i==selected)lv_obj_remove_flag(detail_labels[i],LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(detail_labels[i],LV_OBJ_FLAG_HIDDEN);
    }
    lv_label_set_text(detail_title,names[selected]);
}
void water_overview_close_details(void)
{
    if(!details)return;
    lv_obj_add_flag(details,LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(overview,LV_OBJ_FLAG_HIDDEN);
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
    lv_obj_add_flag(overview,LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(details,LV_OBJ_FLAG_HIDDEN);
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
void water_overview_render(const water_display_data_t *d)
{
    if(!overview)return;
    const water_display_data_t empty={0};
    if(!d)d=&empty;
#if !CONFIG_HMI_DEVELOPMENT_SIMULATOR
    if(d->simulated)d=&empty;
#endif
    char flow[40],total[40],month[40];
    number(flow,sizeof flow,d->flow_lpm,"L/min");
    number(total,sizeof total,d->total_m3,"m3");
    number(month,sizeof month,d->month_m3,"m3");
    lv_label_set_text(banner,d->simulated?"SIMULATION - NOT LIVE":
        "Water telemetry - read only");
    color(banner,d->simulated?YELLOW:MUTED);
    const bool flowing=water_reading_valid(d->flow_lpm)&&d->flow_lpm.value>0;
    for(unsigned i=0;i<NODES-1;i++){
        lv_label_set_text(flow_links[i],flowing?LV_SYMBOL_RIGHT:"-");
        color(flow_links[i],flowing?BLUE:BORDER);
    }
    lv_label_set_text(metric[0],flow);
    lv_label_set_text(metric[1],total);
    lv_label_set_text(metric[2],month);
    lv_label_set_text(node_states[0],water_valve_feedback(d->valve)?
        (d->valve==WATER_VALVE_OPEN?"OPEN":"CLOSED"):
        d->valve==WATER_VALVE_COMMAND_OPEN||d->valve==WATER_VALVE_COMMAND_CLOSED?"CMD ONLY":"UNKNOWN");
    color(node_states[0],water_valve_feedback(d->valve)?BLUE:YELLOW);
    lv_label_set_text(node_states[1],water_reading_valid(d->flow_lpm)?
        (d->flow_lpm.value>0?"FLOW >":"NO FLOW"):"UNKNOWN");
    color(node_states[1],water_reading_valid(d->flow_lpm)?BLUE:YELLOW);
    lv_label_set_text(node_states[5],d->softener_status?d->softener_status:"UNKNOWN");
    lv_label_set_text(node_states[6],water_reading_valid(d->flow_lpm)?
        (d->flow_lpm.value>0?"FLOW >":"NO FLOW"):"UNKNOWN");
    lv_label_set_text_fmt(detail_labels[0],"Main valve: %s\nPhysical feedback: %s\nNo valve control from this view.",
        valve_text(d->valve),water_valve_feedback(d->valve)?"Available":"Not available");
    lv_label_set_text_fmt(detail_labels[1],"Current flow: %s\nCumulative meter: %s\nMonth: %s",flow,total,month);
    lv_label_set_text_fmt(detail_labels[5],"Softener: %s\nNo salt measurement or refill recording configured.",
        d->softener_status?d->softener_status:"UNKNOWN");
    lv_label_set_text_fmt(detail_labels[6],"Flow: %s\nMonth: %s",flow,month);

    const water_leak_state_t ls=water_leak_summary(d->leaks,d->leak_count);
    size_t wet=0,unknown=0;
    for(size_t i=0;d->leaks&&i<d->leak_count;i++){
        if(d->leaks[i].state==WATER_WET)wet++;
        else if(d->leaks[i].state!=WATER_DRY)unknown++;
    }
    lv_label_set_text_fmt(alarm,"LEAKS: %s  |  Wet %u  Unknown %u",leak_text(ls),(unsigned)wet,(unsigned)unknown);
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
        lv_label_set_text(node_states[i+2],life_text(s));
        color(node_states[i+2],life_color(s));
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
        number(volume,sizeof volume,f->volume_l,"L");
        number(vlimit,sizeof vlimit,f->volume_limit_l,"L");
        number(age,sizeof age,f->age_days,"days");
        number(alimit,sizeof alimit,f->age_limit_days,"days");
        lv_label_set_text_fmt(detail_labels[i+2],
            "Cartridge: %s\nLast replacement: %s\nLife estimate: %s%s\nVolume: %s / %s\nAge: %s / %s\nService recording not configured.",
            f->cartridge?f->cartridge:"Unknown",f->last_service?f->last_service:"Unknown",
            life_text(s),water_filter_incomplete(f)?" (incomplete)":"",
            f->volume_enabled?volume:"Disabled",f->volume_enabled?vlimit:"--",
            f->time_enabled?age:"Disabled",f->time_enabled?alimit:"--");
    }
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
        d.valve=scenario==0?WATER_VALVE_OPEN:WATER_VALVE_COMMAND_CLOSED;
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
    bench(++scenario%3);
}
#endif

void water_overview_create(lv_obj_t *parent)
{
    overview=box(parent,BG,LV_FLEX_FLOW_COLUMN,0,4);
    lv_obj_set_width(overview,lv_pct(100));
    lv_obj_set_flex_grow(overview,1);
    lv_obj_t *top=box(overview,CARD,LV_FLEX_FLOW_ROW,4,4);
    lv_obj_set_size(top,lv_pct(100),32);
    banner=label(top,"",MUTED);
    lv_obj_set_flex_grow(banner,1);
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
    lv_obj_t *next=button(top,"Next case",cycle,NULL);
    lv_obj_set_size(next,115,26);
#endif
    lv_obj_t *pipeline=box(overview,BG,LV_FLEX_FLOW_ROW,0,4);
    lv_obj_set_size(pipeline,lv_pct(100),64);
    lv_obj_set_flex_align(pipeline,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    for(unsigned i=0;i<NODES;i++){
        lv_obj_t *b=box(pipeline,CARD,LV_FLEX_FLOW_COLUMN,3,3);
        lv_obj_set_width(b,0);
        lv_obj_set_flex_grow(b,1);
        lv_obj_set_height(b,lv_pct(100));
        lv_obj_add_flag(b,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b,select_node,LV_EVENT_CLICKED,&node_ids[i]);
        line(b,names[i],TEXT);
        node_states[i]=line(b,"UNKNOWN",MUTED);
        if(i<NODES-1)flow_links[i]=label(pipeline,"-",BORDER);
    }
    lv_obj_t *metrics=box(overview,HEADER,LV_FLEX_FLOW_ROW,5,4);
    lv_obj_set_size(metrics,lv_pct(100),52);
    static const char *const metric_names[]={"Flow","Meter total","This month"};
    for(unsigned i=0;i<3;i++){
        lv_obj_t *item=box(metrics,HEADER,LV_FLEX_FLOW_COLUMN,0,1);
        lv_obj_set_width(item,0);lv_obj_set_flex_grow(item,1);
        lv_obj_set_height(item,lv_pct(100));
        label(item,metric_names[i],MUTED);
        metric[i]=line(item,"--",BLUE);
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
        lv_obj_set_height(item,34);
        lv_obj_add_flag(item,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(item,select_node,LV_EVENT_CLICKED,&node_ids[i+2]);
        filter_state[i]=line(item,"UNKNOWN",MUTED);
        filter_bar[i]=lv_bar_create(item);
        lv_obj_set_size(filter_bar[i],lv_pct(100),5);
        lv_bar_set_range(filter_bar[i],0,100);
    }
    line(panels[2],"Maintenance log",TEXT);log_list=scroll_list(panels[2]);
    details=box(parent,CARD,LV_FLEX_FLOW_COLUMN,12,8);
    lv_obj_set_width(details,lv_pct(100));lv_obj_set_flex_grow(details,1);
    detail_title=line(details,"Details",TEXT);
    for(unsigned i=0;i<NODES;i++){
        detail_labels[i]=label(details,"Unknown",TEXT);
        lv_obj_set_width(detail_labels[i],lv_pct(100));
        lv_label_set_long_mode(detail_labels[i],LV_LABEL_LONG_WRAP);
        lv_obj_add_flag(detail_labels[i],LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_t *b=button(details,"Back",back,NULL);lv_obj_set_size(b,120,48);
    water_overview_close_details();
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
    bench(0);
#else
    water_overview_render(NULL);
#endif
}

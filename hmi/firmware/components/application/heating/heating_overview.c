#include "heating_overview.h"
#include "indoor_zone_view.h"
#include "product_ui.h"
#include "sdkconfig.h"
#include <stdio.h>

enum { BG=0x10171F,CARD=0x151E28,HEADER=0x202B37,BORDER=0x344251,
       TEXT=0xEDF3F7,MUTED=0xA9BCCB,BLUE=0x49BDE9,GREEN=0x65D2A7,
       YELLOW=0xEDC35B,RED=0xF07878 };
static lv_obj_t *overview,*banner,*mode,*supply,*return_temp,*dhw,*target,
    *modulation,*cop,*vent,*cleaning,*replacement,*extras,*chart,*defrost_count,
    *chart_unit,*defrost_cells[HVAC_HISTORY_HOURS];
static lv_chart_series_t *mod_series;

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
static lv_obj_t *label(lv_obj_t *p,const char *s,uint32_t color,const lv_font_t *font)
{
    lv_obj_t *o=lv_label_create(p);
    lv_label_set_text(o,s);
    lv_obj_set_style_text_color(o,lv_color_hex(color),0);
    lv_obj_set_style_text_font(o,font,0);
    return o;
}
static lv_obj_t *line(lv_obj_t *p,const char *s,uint32_t color)
{
    lv_obj_t *o=label(p,s,color,&lv_font_montserrat_16);
    lv_obj_set_width(o,lv_pct(100));
    lv_label_set_long_mode(o,LV_LABEL_LONG_DOT);
    return o;
}
static void reading(lv_obj_t *o,const char *name,hvac_reading_t r,const char *unit,bool valid)
{
    char s[96];
    if(valid)snprintf(s,sizeof s,"%s: %.1f %s",name,r.value,unit);
    else snprintf(s,sizeof s,"%s: -- %s",name,unit);
    lv_label_set_text(o,s);
    lv_obj_set_style_text_color(o,lv_color_hex(valid?TEXT:MUTED),0);
}
static const char *mode_text(hvac_mode_t m)
{
    switch(m){
    case HVAC_MODE_IDLE:return "Idle";
    case HVAC_MODE_HEATING:return "Heating";
    case HVAC_MODE_DHW:return "DHW";
    case HVAC_MODE_DEFROST:return "Defrost";
    case HVAC_MODE_FAULT:return "Fault";
    default:return "Unknown";
    }
}
static const char *mod_unit(hvac_mod_unit_t u)
{
    return u==HVAC_MOD_PERCENT?"%":u==HVAC_MOD_HZ?"Hz":"";
}
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
static lv_obj_t *button(lv_obj_t *p,const char *text,lv_event_cb_t cb)
{
    lv_obj_t *b=lv_button_create(p);
    lv_obj_set_style_bg_color(b,lv_color_hex(HEADER),0);
    lv_obj_center(label(b,text,TEXT,&lv_font_montserrat_16));
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,NULL);
    return b;
}
#endif
void heating_overview_render(const hvac_display_data_t *d)
{
    if(!overview)return;
    const hvac_display_data_t empty={0};
    if(!d)d=&empty;
#if !CONFIG_HMI_DEVELOPMENT_SIMULATOR
    if(d->simulated)d=&empty;
#endif
    lv_label_set_text(banner,d->simulated?"SIMULATION - NOT LIVE":"HVAC telemetry - read only");
    lv_obj_set_style_text_color(banner,lv_color_hex(d->simulated?YELLOW:MUTED),0);
    lv_label_set_text_fmt(mode,"Mode: %s",mode_text(d->mode));
    reading(supply,"Supply",d->supply,"C",hvac_reading_valid(d->supply,-100,200));
    reading(return_temp,"Return",d->return_temp,"C",hvac_reading_valid(d->return_temp,-100,200));
    reading(dhw,"Cylinder",d->dhw,"C",hvac_reading_valid(d->dhw,-100,200));
    reading(target,"Target",d->dhw_target,"C",hvac_reading_valid(d->dhw_target,-100,200));
    reading(modulation,"Modulation",d->modulation,mod_unit(d->modulation_unit),
        hvac_modulation_valid(d->modulation,d->modulation_unit));
    const char *cop_name=d->cop_scope==HVAC_COP_SYSTEM?"System COP":
        d->cop_scope==HVAC_COP_COMPRESSOR?"Compressor COP":"COP";
    reading(cop,cop_name,d->cop,"",hvac_cop_valid(d->cop,d->cop_scope)&&
        (d->mode==HVAC_MODE_HEATING||d->mode==HVAC_MODE_DHW));
    lv_label_set_text_fmt(vent,"Status: %s",d->ventilation_status?d->ventilation_status:"Unknown");
    lv_label_set_text_fmt(cleaning,"Cleaned: %s",d->last_cleaning?d->last_cleaning:"Unknown");
    lv_label_set_text_fmt(replacement,"Replaced: %s",d->last_replacement?d->last_replacement:"Unknown");
    lv_obj_clean(extras);
    for(size_t i=0;d->extra_temperatures&&i<d->extra_count;i++){
        const hvac_sensor_t *s=&d->extra_temperatures[i];
        reading(line(extras,"",TEXT),s->name?s->name:"Unnamed",s->temperature,"C",
            hvac_reading_valid(s->temperature,-100,200));
    }
    indoor_zone_shared_render(d->zones,d->zone_count,d->simulated);
    unsigned count=0;
    if(hvac_defrost_count(d,&count))lv_label_set_text_fmt(defrost_count,"Defrost starts: %u",count);
    else lv_label_set_text(defrost_count,"Defrost starts: unknown");
    size_t n=d->history?d->history_count:0;
    if(n>HVAC_HISTORY_HOURS)n=HVAC_HISTORY_HOURS;
    const size_t start=d->history_count>=n?d->history_count-n:0;
    int32_t ymax=d->modulation_unit==HVAC_MOD_PERCENT?100:10;
    for(size_t i=0;i<n;i++){
        hvac_reading_t r=d->history[start+i].modulation;
        if(hvac_modulation_valid(r,d->modulation_unit)&&r.value>ymax)ymax=(int32_t)ceil(r.value);
    }
    lv_chart_set_range(chart,LV_CHART_AXIS_PRIMARY_Y,0,ymax);
    if(d->modulation_unit==HVAC_MOD_PERCENT||d->modulation_unit==HVAC_MOD_HZ)
        lv_label_set_text_fmt(chart_unit,"0 - %ld %s",(long)ymax,mod_unit(d->modulation_unit));
    else lv_label_set_text(chart_unit,"Unit unknown");
    for(unsigned i=0;i<HVAC_HISTORY_HOURS;i++){
        hvac_hour_t h={0};
        if(i>=HVAC_HISTORY_HOURS-n)h=d->history[start+i-(HVAC_HISTORY_HOURS-n)];
        const int32_t v=hvac_modulation_valid(h.modulation,d->modulation_unit)?
            (int32_t)round(h.modulation.value):LV_CHART_POINT_NONE;
        lv_chart_set_value_by_id(chart,mod_series,i,v);
        lv_obj_set_style_bg_color(defrost_cells[i],lv_color_hex(
            h.defrost==HVAC_DEFROST_YES?YELLOW:h.defrost==HVAC_DEFROST_NO?BORDER:BG),0);
    }
    lv_chart_refresh(chart);
}

#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
#define V(x) {HVAC_VALID,(x)}
static const indoor_zone_t zones_full[]={
    {"sample_a","Living room","Ground floor",V(22.1)},
    {"sample_b","Dining room","Ground floor",V(21.9)},
    {"sample_c","Bedroom","Upper floor",V(24.2)},
    {"sample_d","Hall","Upper floor",V(23.8)}
};
static const indoor_zone_t zones_partial[]={
    {"sample_a","Living room","Ground floor",V(22.1)},
    {"sample_b","Dining room","Ground floor",{HVAC_STALE,21.9}},
    {"sample_c","Bedroom","Upper floor",V(24.2)},
    {"sample_d","Hall","Upper floor",{HVAC_MISSING,0}}
};
static const hvac_sensor_t sensors[]={{"Outdoor",V(2.4)},{"Requested supply",V(34)}};
static const hvac_hour_t history[HVAC_HISTORY_HOURS]={
    {V(30),HVAC_DEFROST_NO},{V(32),HVAC_DEFROST_NO},{V(0),HVAC_DEFROST_YES},
    {V(50),HVAC_DEFROST_NO},{V(41),HVAC_DEFROST_NO},{V(34),HVAC_DEFROST_NO},
    {V(28),HVAC_DEFROST_NO},{V(0),HVAC_DEFROST_YES},{V(56),HVAC_DEFROST_NO},
    {V(40),HVAC_DEFROST_NO},{V(35),HVAC_DEFROST_NO},{{0,0},HVAC_DEFROST_UNKNOWN},
    {V(25),HVAC_DEFROST_NO},{V(22),HVAC_DEFROST_NO},{V(24),HVAC_DEFROST_NO},
    {V(28),HVAC_DEFROST_NO},{V(39),HVAC_DEFROST_NO},{V(40),HVAC_DEFROST_NO},
    {V(41),HVAC_DEFROST_NO},{V(45),HVAC_DEFROST_NO},{V(50),HVAC_DEFROST_NO},
    {V(47),HVAC_DEFROST_NO},{V(41),HVAC_DEFROST_NO},{V(38),HVAC_DEFROST_NO}
};
static void bench(unsigned scenario)
{
    hvac_display_data_t d={.simulated=true};
    if(scenario!=2){
        d.supply=(hvac_reading_t)V(34.5);d.return_temp=(hvac_reading_t)V(29.2);
        d.dhw=(hvac_reading_t)V(48);d.dhw_target=(hvac_reading_t)V(50);
        d.modulation=(hvac_reading_t)V(scenario==0?38:0);
        d.modulation_unit=HVAC_MOD_PERCENT;
        d.mode=scenario==0?HVAC_MODE_HEATING:HVAC_MODE_IDLE;
        d.cop=(hvac_reading_t)V(3.7);d.cop_scope=HVAC_COP_SYSTEM;
        d.ventilation_status=scenario==0?"Running":NULL;
        d.last_cleaning="2026-10-12";d.last_replacement="2026-06-01";
        d.zones=scenario==0?zones_full:zones_partial;d.zone_count=4;
        d.extra_temperatures=sensors;d.extra_count=2;
        d.history=history;d.history_count=HVAC_HISTORY_HOURS;
        /* One unknown history bucket means the full-window count is unknown. */
        d.defrost_count_known=false;
        if(scenario==1){
            d.supply.state=HVAC_STALE;
            d.history=NULL;d.history_count=0;
            /* Explicit complete event count may be available independently. */
            d.defrost_count_known=true;d.defrost_starts=0;
        }
    }
    heating_overview_render(&d);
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

void heating_overview_create(lv_obj_t *parent)
{
    overview=box(parent,BG,LV_FLEX_FLOW_COLUMN,0,4);
    lv_obj_set_width(overview,lv_pct(100));lv_obj_set_flex_grow(overview,1);
    lv_obj_t *top=box(overview,CARD,LV_FLEX_FLOW_ROW,3,4);
    lv_obj_set_size(top,lv_pct(100),30);
    banner=label(top,"",MUTED,&lv_font_montserrat_16);
    lv_obj_set_flex_grow(banner,1);
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
    lv_obj_t *next=button(top,"Next case",cycle);lv_obj_set_size(next,115,25);
#endif
    lv_obj_t *panels=box(overview,BG,LV_FLEX_FLOW_ROW,0,5);
    lv_obj_set_size(panels,lv_pct(100),179);
    lv_obj_t *p[3];
    for(unsigned i=0;i<3;i++){
        p[i]=box(panels,CARD,LV_FLEX_FLOW_COLUMN,7,3);
        lv_obj_set_width(p[i],0);lv_obj_set_flex_grow(p[i],1);
        lv_obj_set_height(p[i],lv_pct(100));
    }
    label(p[0],"Heating",BLUE,&lv_font_montserrat_16);
    mode=line(p[0],"Mode: Unknown",TEXT);
    supply=line(p[0],"Supply: --",TEXT);
    return_temp=line(p[0],"Return: --",TEXT);
    modulation=line(p[0],"Modulation: --",TEXT);
    cop=line(p[0],"COP: --",TEXT);
    extras=box(p[0],CARD,LV_FLEX_FLOW_COLUMN,0,2);
    lv_obj_set_width(extras,lv_pct(100));lv_obj_set_flex_grow(extras,1);
    lv_obj_add_flag(extras,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(extras,LV_DIR_VER);
    label(p[1],"Domestic hot water",BLUE,&lv_font_montserrat_16);
    dhw=line(p[1],"Cylinder: --",TEXT);target=line(p[1],"Target: --",TEXT);
    label(p[2],"Ventilation",BLUE,&lv_font_montserrat_16);
    vent=line(p[2],"Status: Unknown",TEXT);
    cleaning=line(p[2],"Cleaned: Unknown",MUTED);
    replacement=line(p[2],"Replaced: Unknown",MUTED);

    indoor_zone_shared_add_summary(p[1]);

    lv_obj_t *hist=box(overview,CARD,LV_FLEX_FLOW_COLUMN,5,3);
    lv_obj_set_width(hist,lv_pct(100));lv_obj_set_flex_grow(hist,1);
    lv_obj_t *head=box(hist,CARD,LV_FLEX_FLOW_ROW,0,8);
    lv_obj_set_size(head,lv_pct(100),20);
    lv_obj_t *title=label(head,"Modulation - last 24h",TEXT,&lv_font_montserrat_16);
    lv_obj_set_flex_grow(title,1);
    chart_unit=label(head,"",MUTED,&lv_font_montserrat_16);
    defrost_count=label(head,"Defrost starts: unknown",YELLOW,&lv_font_montserrat_16);
    chart=lv_chart_create(hist);lv_obj_set_width(chart,lv_pct(100));lv_obj_set_flex_grow(chart,1);
    lv_obj_set_style_bg_color(chart,lv_color_hex(BG),0);
    lv_obj_set_style_pad_all(chart,0,0);
    lv_obj_set_style_size(chart,0,0,LV_PART_INDICATOR);
    lv_chart_set_type(chart,LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(chart,HVAC_HISTORY_HOURS);
    lv_chart_set_div_line_count(chart,3,0);
    mod_series=lv_chart_add_series(chart,lv_color_hex(BLUE),LV_CHART_AXIS_PRIMARY_Y);
    lv_obj_t *strip=box(hist,BG,LV_FLEX_FLOW_ROW,0,0);
    lv_obj_set_size(strip,lv_pct(100),7);
    for(unsigned i=0;i<HVAC_HISTORY_HOURS;i++){
        lv_obj_t *cell=box(strip,BG,LV_FLEX_FLOW_ROW,0,0);
        lv_obj_set_width(cell,0);lv_obj_set_flex_grow(cell,1);
        lv_obj_set_height(cell,7);defrost_cells[i]=cell;
    }
    lv_obj_t *legend=box(hist,CARD,LV_FLEX_FLOW_ROW,0,5);
    lv_obj_set_size(legend,lv_pct(100),18);
    label(legend,"-24h",MUTED,&lv_font_montserrat_16);
    lv_obj_t *key=label(legend,"Yellow: defrost  |  Dark: unknown",YELLOW,&lv_font_montserrat_16);
    lv_obj_set_flex_grow(key,1);lv_obj_set_style_text_align(key,LV_TEXT_ALIGN_CENTER,0);
    label(legend,"Now",MUTED,&lv_font_montserrat_16);
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
    bench(0);
#else
    heating_overview_render(NULL);
#endif
}

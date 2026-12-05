#include "vrf_overview.h"
#include "indoor_zone_view.h"
#include "product_ui.h"
#include "sdkconfig.h"
#include <stdio.h>

enum { BG=0x10171F,CARD=0x151E28,HEADER=0x202B37,BORDER=0x344251,
       TEXT=0xEDF3F7,MUTED=0xA9BCCB,BLUE=0x49BDE9,GREEN=0x65D2A7,
       YELLOW=0xEDC35B,RED=0xF07878 };
static lv_obj_t *overview,*details,*detail_text,*banner,*system_label,*load,*efficiency,*summary,*grid,*detail_id,*detail_source;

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
static lv_obj_t *label(lv_obj_t *p,const char *s,uint32_t c)
{
    lv_obj_t *o=lv_label_create(p);
    lv_obj_set_style_text_font(o,&lv_font_montserrat_16,0);
    lv_obj_set_style_text_color(o,lv_color_hex(c),0);
    lv_label_set_text(o,s);
    return o;
}
static lv_obj_t *line(lv_obj_t *p,const char *s,uint32_t c)
{
    lv_obj_t *o=label(p,s,c);
    lv_obj_set_width(o,lv_pct(100));
    lv_label_set_long_mode(o,LV_LABEL_LONG_DOT);
    return o;
}
static const char *state_text(vrf_state_t state,hvac_quality_t quality)
{
    if(quality==HVAC_STALE)return "STALE";
    if(quality==HVAC_UNSUPPORTED)return "UNSUPPORTED";
    if(quality==HVAC_INVALID)return "INVALID";
    if(quality!=HVAC_VALID)return "UNKNOWN";
    switch(state){
    case VRF_OFF:return "OFF";
    case VRF_IDLE:return "IDLE";
    case VRF_HEATING:return "HEATING";
    case VRF_COOLING:return "COOLING";
    case VRF_FAN:return "FAN";
    case VRF_FAULT:return "FAULT";
    default:return "UNKNOWN";
    }
}
static uint32_t state_color(vrf_state_t s)
{
    return s==VRF_FAULT?RED:s==VRF_HEATING?YELLOW:s==VRF_COOLING?BLUE:
           s==VRF_FAN?GREEN:MUTED;
}
static void temperature(char *out,size_t size,hvac_reading_t r)
{
    if(hvac_reading_valid(r,-100,100))snprintf(out,size,"%.1f C",r.value);
    else snprintf(out,size,"-- C");
}
void vrf_overview_close_details(void)
{
    if(!details)return;
    lv_obj_add_flag(details,LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(detail_id,"");
    lv_obj_remove_flag(overview,LV_OBJ_FLAG_HIDDEN);
}
static void back(lv_event_t *e)
{
    (void)e;
    vrf_overview_close_details();
    product_ui_note_input();
}
static void open_unit(lv_event_t *e)
{
    lv_obj_t *source=lv_event_get_user_data(e);
    lv_obj_t *tile=lv_event_get_current_target(e);
    lv_obj_t *id=lv_obj_get_child(tile,3);
    lv_label_set_text(detail_id,lv_label_get_text(id));
    lv_label_set_text(detail_source,lv_label_get_text(banner));
    lv_label_set_text(detail_text,lv_label_get_text(source));
    lv_obj_add_flag(overview,LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(details,LV_OBJ_FLAG_HIDDEN);
    product_ui_note_input();
}
static lv_obj_t *button(lv_obj_t *p,const char *text,lv_event_cb_t cb)
{
    lv_obj_t *b=lv_button_create(p);
    lv_obj_set_style_bg_color(b,lv_color_hex(HEADER),0);
    lv_obj_center(label(b,text,TEXT));
    lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,NULL);
    return b;
}
void vrf_overview_render(const vrf_display_data_t *d)
{
    if(!overview)return;
    const vrf_display_data_t empty={0};
    if(!d)d=&empty;
#if !CONFIG_HMI_DEVELOPMENT_SIMULATOR
    if(d->simulated)d=&empty;
#endif
    lv_label_set_text(banner,d->simulated?"SIMULATION - NOT LIVE":"VRF telemetry - read only");
    lv_obj_set_style_text_color(banner,lv_color_hex(d->simulated?YELLOW:MUTED),0);
    lv_label_set_text_fmt(system_label,"System: %s",state_text(d->system_state,d->system_quality));
    char text[96];
    if(hvac_modulation_valid(d->modulation,d->modulation_unit))
        snprintf(text,sizeof text,"Modulation: %.1f %s",d->modulation.value,
            d->modulation_unit==HVAC_MOD_PERCENT?"%":"Hz");
    else snprintf(text,sizeof text,"Modulation: --");
    lv_label_set_text(load,text);
    if(vrf_efficiency_valid(d))
        snprintf(text,sizeof text,"%s: %.2f%s",
            d->efficiency_kind==VRF_EFF_HEATING_COP?"Heating COP":"Cooling EER",
            d->efficiency.value,d->efficiency_kind==VRF_EFF_COOLING_EER_WW?" W/W":"");
    else snprintf(text,sizeof text,"Efficiency: --");
    lv_label_set_text(efficiency,text);
    const vrf_summary_t s=vrf_summary(d->units,d->unit_count);
    const bool system_fault=d->system_quality==HVAC_VALID&&d->system_state==VRF_FAULT;
    lv_label_set_text_fmt(summary,"Units: %u/%u available | %u active | %u faults%s",
        (unsigned)s.available,(unsigned)s.total,(unsigned)s.active,(unsigned)s.faults,
        system_fault?" | SYSTEM FAULT":"");
    lv_obj_set_style_text_color(summary,lv_color_hex(system_fault||s.faults?RED:
        s.available<s.total||!s.total?YELLOW:MUTED),0);
    /* Preserve an open detail only for the same stable ID, refreshing all
     * values from this render. Never retain borrowed source pointers. */
    const bool detail_open=!lv_obj_has_flag(details,LV_OBJ_FLAG_HIDDEN);
    const char *selected=lv_label_get_text(detail_id);
    size_t selected_index=0;
    const bool preserve=detail_open&&vrf_find_unit(d->units,d->unit_count,selected,&selected_index);
    const int32_t scroll_y=lv_obj_get_scroll_y(grid);
    lv_obj_clean(grid);
    if(!s.total){
        vrf_overview_close_details();
        line(grid,"No configured unit data",MUTED);return;
    }
    for(size_t i=0;i<d->unit_count;i++){
        const vrf_unit_t *u=&d->units[i];
        const char *name=u->name?u->name:u->id?u->id:"Unnamed";
        const char *state=state_text(u->state,u->quality);
        lv_obj_t *tile=box(grid,CARD,LV_FLEX_FLOW_COLUMN,5,3);
        lv_obj_set_width(tile,lv_pct(31));
        lv_obj_set_height(tile,57);
        lv_obj_add_flag(tile,LV_OBJ_FLAG_CLICKABLE);
        line(tile,name,TEXT);
        line(tile,state,state_color(vrf_effective_state(u)));
        char temp[32],setpoint[32];
        temperature(temp,sizeof temp,u->local_temperature);
        temperature(setpoint,sizeof setpoint,u->setpoint);
        lv_obj_t *payload=label(tile,"",TEXT);
        lv_obj_add_flag(payload,LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text_fmt(payload,"Unit: %s\nID: %s\nState: %s\nEquipment-local temperature: %s\nSetpoint: %s\nDiagnostics: %s\nRead-only; no equipment control.",
            name,u->id?u->id:"Unknown",state,temp,setpoint,
            u->quality==HVAC_VALID&&u->diagnostic?u->diagnostic:"Unavailable");
        lv_obj_t *id=label(tile,u->id?u->id:"",TEXT);
        lv_obj_add_flag(id,LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_event_cb(tile,open_unit,LV_EVENT_CLICKED,payload);
        if(preserve&&i==selected_index){
            lv_label_set_text(detail_text,lv_label_get_text(payload));
            lv_label_set_text(detail_source,lv_label_get_text(banner));
        }
    }
    if(!preserve)vrf_overview_close_details();
    lv_obj_update_layout(grid);
    lv_obj_scroll_to_y(grid,scroll_y,LV_ANIM_OFF);
}

#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
#define V(x) {HVAC_VALID,(x)}
static const vrf_unit_t examples[]={
    {"sample_1","Unit 01",NULL,VRF_HEATING,HVAC_VALID,V(22.1),V(23)},
    {"sample_2","Unit 02",NULL,VRF_IDLE,HVAC_VALID,V(23.2),V(23)},
    {"sample_3","Unit 03",NULL,VRF_OFF,HVAC_VALID,{0,0},{0,0}},
    {"sample_4","Unit 04",NULL,VRF_HEATING,HVAC_VALID,V(21.3),V(23)},
    {"sample_5","Unit 05",NULL,VRF_FAN,HVAC_VALID,V(22.8),{0,0}},
    {"sample_6","Unit 06",NULL,VRF_UNKNOWN,HVAC_MISSING,{0,0},{0,0}},
    {"sample_7","Unit 07",NULL,VRF_IDLE,HVAC_VALID,V(24),V(24)},
    {"sample_8","Unit 08",NULL,VRF_OFF,HVAC_STALE,{HVAC_STALE,24},{0,0}},
    {"sample_9","Unit 09",NULL,VRF_OFF,HVAC_VALID,{0,0},{0,0}},
    {"sample_10","Extra unit 10",NULL,VRF_OFF,HVAC_VALID,{0,0},{0,0}},
    {"sample_11","Extra unit 11","Sample fault",VRF_FAULT,HVAC_VALID,{0,0},{0,0}}
};
static void bench(unsigned scenario)
{
    vrf_display_data_t d={.simulated=true};
    vrf_unit_t cooling[9];
    if(scenario!=3){
        d.units=examples;d.unit_count=scenario==1?11:9;
        d.system_state=scenario==1?VRF_FAULT:VRF_HEATING;
        d.system_quality=HVAC_VALID;
        d.modulation=(hvac_reading_t)V(42);
        d.modulation_unit=HVAC_MOD_PERCENT;
        d.efficiency=(hvac_reading_t)V(3.2);
        d.efficiency_kind=VRF_EFF_HEATING_COP;
        if(scenario==2){
            memcpy(cooling,examples,sizeof cooling);
            cooling[0].state=VRF_COOLING;
            cooling[3].state=VRF_COOLING;
            cooling[5].quality=HVAC_UNSUPPORTED;
            d.units=cooling;
            d.system_state=VRF_COOLING;
            d.efficiency=(hvac_reading_t)V(3.6);
            d.efficiency_kind=VRF_EFF_COOLING_EER_WW;
        }
    }
    vrf_overview_render(&d);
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

void vrf_overview_create(lv_obj_t *parent)
{
    overview=box(parent,BG,LV_FLEX_FLOW_COLUMN,0,4);
    lv_obj_set_width(overview,lv_pct(100));
    lv_obj_set_flex_grow(overview,1);
    lv_obj_t *top=box(overview,CARD,LV_FLEX_FLOW_ROW,3,4);
    lv_obj_set_size(top,lv_pct(100),30);
    banner=label(top,"",MUTED);lv_obj_set_flex_grow(banner,1);
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
    lv_obj_t *next=button(top,"Next case",cycle);lv_obj_set_size(next,115,25);
#endif
    lv_obj_t *stats=box(overview,BG,LV_FLEX_FLOW_ROW,0,5);
    lv_obj_set_size(stats,lv_pct(100),100);
    lv_obj_t *left=box(stats,CARD,LV_FLEX_FLOW_COLUMN,7,3);
    lv_obj_set_width(left,0);lv_obj_set_flex_grow(left,2);lv_obj_set_height(left,lv_pct(100));
    system_label=line(left,"System: Unknown",TEXT);
    load=line(left,"Modulation: --",TEXT);
    efficiency=line(left,"Efficiency: --",TEXT);
    lv_obj_t *right=box(stats,CARD,LV_FLEX_FLOW_COLUMN,5,3);
    lv_obj_set_width(right,0);lv_obj_set_flex_grow(right,1);lv_obj_set_height(right,lv_pct(100));
    indoor_zone_shared_add_summary(right);
    summary=line(overview,"Units: unknown",YELLOW);
    grid=box(overview,BG,LV_FLEX_FLOW_ROW_WRAP,0,5);
    lv_obj_set_width(grid,lv_pct(100));lv_obj_set_flex_grow(grid,1);
    lv_obj_add_flag(grid,LV_OBJ_FLAG_SCROLLABLE);lv_obj_set_scroll_dir(grid,LV_DIR_VER);
    details=box(parent,CARD,LV_FLEX_FLOW_COLUMN,10,7);
    lv_obj_set_width(details,lv_pct(100));lv_obj_set_flex_grow(details,1);
    lv_obj_t *b=button(details,"Back",back);lv_obj_set_size(b,120,48);
    detail_id=label(details,"",TEXT);
    lv_obj_add_flag(detail_id,LV_OBJ_FLAG_HIDDEN);
    detail_source=line(details,"",YELLOW);
    detail_text=label(details,"",TEXT);
    lv_obj_set_width(detail_text,lv_pct(100));lv_label_set_long_mode(detail_text,LV_LABEL_LONG_WRAP);
    lv_obj_add_flag(details,LV_OBJ_FLAG_SCROLLABLE);lv_obj_set_scroll_dir(details,LV_DIR_VER);
    vrf_overview_close_details();
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
    bench(0);
#else
    vrf_overview_render(NULL);
#endif
}

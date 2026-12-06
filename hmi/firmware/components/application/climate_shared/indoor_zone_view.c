#include "indoor_zone_view.h"
#include <stdio.h>
enum { TEXT=0xEDF3F7,MUTED=0xA9BCCB,BLUE=0x49BDE9,HEADER=0x202B37,CARD=0x151E28 };
enum { SUMMARY_CAPACITY=2 };
typedef struct { lv_obj_t *average,*coverage; } summary_t;
static summary_t summaries[SUMMARY_CAPACITY];
static unsigned summary_count;
static lv_obj_t *list,*source_label;
static lv_event_cb_t open_event;
static char average_text[64]="-- C";
static char coverage_text[64]="0/0 zones";
static lv_obj_t *label(lv_obj_t *p,const char *s,uint32_t color,const lv_font_t *font)
{
    lv_obj_t *l=lv_label_create(p);
    lv_label_set_text(l,s);
    lv_obj_set_style_text_color(l,lv_color_hex(color),0);
    lv_obj_set_style_text_font(l,font,0);
    return l;
}
void indoor_zone_shared_create(lv_obj_t *details_parent,lv_event_cb_t open_cb)
{
    open_event=open_cb;
    source_label=label(details_parent,"Zone telemetry - read only",MUTED,&lv_font_montserrat_16);
    list=lv_obj_create(details_parent);
    lv_obj_remove_style_all(list);
    lv_obj_set_style_bg_color(list,lv_color_hex(CARD),0);
    lv_obj_set_style_bg_opa(list,LV_OPA_COVER,0);
    lv_obj_set_style_pad_all(list,4,0);
    lv_obj_set_style_pad_gap(list,6,0);
    lv_obj_set_flex_flow(list,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_width(list,lv_pct(100));
    lv_obj_set_flex_grow(list,1);
    lv_obj_add_flag(list,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(list,LV_DIR_VER);
}
void indoor_zone_shared_add_summary(lv_obj_t *parent)
{
    if(summary_count>=SUMMARY_CAPACITY)return;
    lv_obj_t *summary=lv_button_create(parent);
    lv_obj_set_size(summary,lv_pct(100),LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(summary,lv_color_hex(HEADER),0);
    lv_obj_set_style_pad_all(summary,5,0);
    lv_obj_set_style_pad_gap(summary,3,0);
    lv_obj_set_flex_flow(summary,LV_FLEX_FLOW_COLUMN);
    label(summary,"Indoor zones  " LV_SYMBOL_RIGHT,TEXT,&lv_font_montserrat_16);
    summary_t *s=&summaries[summary_count++];
    s->average=label(summary,average_text,BLUE,&lv_font_montserrat_24);
    s->coverage=label(summary,coverage_text,MUTED,&lv_font_montserrat_16);
    lv_obj_add_event_cb(summary,open_event,LV_EVENT_CLICKED,NULL);
}
static const char *floor_name(const indoor_zone_t *z)
{
    return z->floor&&*z->floor?z->floor:"Unassigned floor";
}
void indoor_zone_shared_render(const indoor_zone_t *z,size_t n,bool simulated)
{
    lv_label_set_text(source_label,simulated?"SIMULATION - NOT LIVE":"Zone telemetry - read only");
    indoor_average_t a=indoor_average(z,n);
    char text[64];
    if(a.valid)snprintf(average_text,sizeof average_text,"%.1f C",a.celsius);
    else snprintf(average_text,sizeof average_text,"-- C");
    snprintf(coverage_text,sizeof coverage_text,"%u/%u zones%s",(unsigned)a.valid,(unsigned)a.total,
        a.valid<a.total?" (partial)":"");
    for(unsigned i=0;i<summary_count;i++){
        lv_label_set_text(summaries[i].average,average_text);
        lv_label_set_text(summaries[i].coverage,coverage_text);
    }
    lv_obj_clean(list);
    if(!a.total){label(list,"No configured zone data",MUTED,&lv_font_montserrat_16);return;}
    for(size_t i=0;z&&i<n;i++){
        if(!indoor_zone_unique(z,i))continue;
        bool seen=false;
        for(size_t j=0;j<i;j++)
            if(indoor_zone_unique(z,j)&&strcmp(floor_name(&z[j]),floor_name(&z[i]))==0){seen=true;break;}
        if(seen)continue;
        label(list,floor_name(&z[i]),BLUE,&lv_font_montserrat_24);
        for(size_t j=i;j<n;j++){
            if(!indoor_zone_unique(z,j)||strcmp(floor_name(&z[i]),floor_name(&z[j]))!=0)continue;
            if(hvac_reading_valid(z[j].temperature,-100,100))
                snprintf(text,sizeof text,"%.1f C",z[j].temperature.value);
            else {
                const char *quality=z[j].temperature.state==HVAC_STALE?"stale":
                    z[j].temperature.state==HVAC_INVALID?"invalid":
                    z[j].temperature.state==HVAC_UNSUPPORTED?"unsupported":"missing";
                snprintf(text,sizeof text,"-- C (%s)",quality);
            }
            lv_obj_t *row=lv_obj_create(list);
            lv_obj_remove_style_all(row);
            lv_obj_remove_flag(row,LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_size(row,lv_pct(100),LV_SIZE_CONTENT);
            lv_obj_set_flex_flow(row,LV_FLEX_FLOW_ROW);
            lv_obj_t *name=label(row,z[j].name?z[j].name:"Unnamed",TEXT,&lv_font_montserrat_16);
            lv_obj_set_width(name,0);
            lv_obj_set_flex_grow(name,1);
            lv_label_set_long_mode(name,LV_LABEL_LONG_WRAP);
            label(row,text,BLUE,&lv_font_montserrat_16);
        }
    }
}

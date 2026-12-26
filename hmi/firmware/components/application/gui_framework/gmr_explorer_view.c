#include "hmi_split_keyboard.h"
#include "gmr_explorer_view.h"
#include "gmr_explorer_model.h"
#include "diagnostics_status_model.h"
#include "diagnostic_history.h"
#include "diagnostic_core_esp.h"
#include "gmr_data.h"
#include "product_ui.h"
#include "esp_attr.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

enum { BG=0x10171F,CARD=0x151E28,BORDER=0x344251,TEXT=0xEDF3F7,
       MUTED=0xA9BCCB,GREEN=0x65D2A7,WARN=0xEDAA53 };
static gmr_explorer_t model;
static lv_obj_t *root,*query,*status,*mode_label,*details,*prev,*next;
static hmi_split_keyboard_t keyboard;
static lv_obj_t *mode,*panels,*health_panel,*health_text,*health_button_label;
static EXT_RAM_BSS_ATTR hmi_diag_snapshot_t health_snapshot;
static bool health_known,show_health;
static bool show_links;
static lv_obj_t *link_panel,*link_button_label,*link_summary[3],*link_header,*link_list;
static lv_obj_t *history_text;
static EXT_RAM_BSS_ATTR char history_buffer[3072];
static EXT_RAM_BSS_ATTR hmi_dcore_dtc_t history_rows[HMI_DCORE_DTCS];
static EXT_RAM_BSS_ATTR char health_buffer[HMI_DIAG_TEXT_CAP];
static lv_obj_t *buttons[GMR_EXPLORER_ROWS],*names[GMR_EXPLORER_ROWS],*values[GMR_EXPLORER_ROWS];
static bool (*clock_ms)(uint64_t *);
static bool query_ok=true,contains,dirty=true;
static gmr_handle_t selected;
static uint64_t selection_revision;
static uint32_t last_tick;
static gmr_result_t latest_status=GMR_BAD_ARGUMENT;

static lv_obj_t *box(lv_obj_t *parent,lv_flex_flow_t flow)
{
    lv_obj_t *o=lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(o,lv_color_hex(CARD),0);
    lv_obj_set_style_bg_opa(o,LV_OPA_COVER,0);
    lv_obj_set_style_pad_all(o,6,0);
    lv_obj_set_style_pad_gap(o,4,0);
    lv_obj_set_flex_flow(o,flow);
    return o;
}
static lv_obj_t *label(lv_obj_t *parent,const char *s,uint32_t color)
{
    lv_obj_t *o=lv_label_create(parent);
    lv_label_set_text(o,s);
    lv_obj_set_style_text_color(o,lv_color_hex(color),0);
    lv_obj_set_style_text_font(o,&lv_font_montserrat_16,0);
    return o;
}
static void set_text(lv_obj_t *o,const char *s)
{
    if(strcmp(lv_label_get_text(o),s))lv_label_set_text(o,s);
}
static lv_obj_t *button(lv_obj_t *parent,const char *s,int width,lv_event_cb_t cb,void *context)
{
    lv_obj_t *o=lv_button_create(parent);
    lv_obj_set_size(o,width,40);
    lv_obj_set_style_bg_color(o,lv_color_hex(BORDER),0);
    lv_obj_center(label(o,s,TEXT));
    lv_obj_add_event_cb(o,cb,LV_EVENT_CLICKED,context);
    return o;
}
static void enable(lv_obj_t *o,bool enabled)
{
    if(enabled)lv_obj_remove_state(o,LV_STATE_DISABLED);
    else lv_obj_add_state(o,LV_STATE_DISABLED);
}
static void hide_keyboard(void)
{
    hmi_split_keyboard_hide(&keyboard);
}
static const char *wire_name(gmr_wire_t t)
{
    switch(t){
    case GMR_WIRE_NATIVE:return "native";case GMR_WIRE_S16:return "S16";
    case GMR_WIRE_U16:return "U16";case GMR_WIRE_S32:return "S32";
    case GMR_WIRE_U32:return "U32";default:return "unknown";
    }
}
static void actor_text(uint32_t mask,char *out,size_t cap)
{
    snprintf(out,cap,"%s%s%s%s%s",mask&GMR_LOCAL?"LOCAL ":"",
        mask&GMR_TRANSPORT?"TRANSPORT ":"",mask&GMR_SIMULATOR?"SIMULATOR ":"",
        mask&GMR_SYSTEM?"SYSTEM ":"",mask?"":"none");
}
static void render_detail(const gmr_directory_row_t *row)
{
    if(!row){set_text(details,"Select an entity to inspect its value and metadata.");return;}
    const gmr_descriptor_t *d=&row->descriptor;
    char value[128],age[48],physical[96],read[64],write[64],content[1152];
    gmr_explorer_value(row,value,sizeof value);
    if(row->age_known)snprintf(age,sizeof age,"%" PRIu64 " ms",row->age_ms);
    else snprintf(age,sizeof age,"unknown");
    if(d->modbus_mapped)snprintf(physical,sizeof physical,"%u-%u (%s, %u decimals, %s first)",
        (unsigned)d->modbus_address,(unsigned)d->modbus_address+(unsigned)d->modbus_words-1,
        wire_name(d->wire_type),(unsigned)d->decimals,d->word_order==GMR_WORDS_LOW_FIRST?"low":"high");
    else snprintf(physical,sizeof physical,"unmapped");
    actor_text(d->read_mask,read,sizeof read);actor_text(d->write_mask,write,sizeof write);
    snprintf(content,sizeof content,
        "%s\n%s\n\nValue: %s\nQuality: %s | Age: %s\nType: %s | Unit: %s\n"
        "Handle: %" PRIu32 " | Name/Value: %" PRIu32 "/%" PRIu32 "\n"
        "Group: %s | Owner: %s\nModbus: %s\nMQTT: %s\nRead: %s\nWrite: %s\n"
        "TTL: %" PRIu32 " ms (0 = no individual TTL)\nSource UTC: %s\n"
        "Transport source (system): %s",
        d->display_name[0]?d->display_name:d->name,d->name,value,
        gmr_explorer_quality(row->sample.quality),age,gmr_explorer_type(d->type),d->unit[0]?d->unit:"none",
        d->handle,row->name_index,row->value_index,d->group,d->owner,physical,
        d->mqtt_topic[0]?d->mqtt_topic:"unassigned in descriptor",read,write,d->max_age_ms,
        row->sample.sample_utc_known?"known":"unknown",
        health_known?hmi_diag_source_health(health_snapshot.status.source):"Unavailable");
    set_text(details,content);
}
static void render(void)
{
    const bool ok=query_ok&&latest_status==GMR_OK&&model.have_page;
    char line[128];
    if(ok)snprintf(line,sizeof line,"%u matches | page %u | rev %" PRIu64 " | gen %" PRIu64,
        (unsigned)model.page.total_matches,(unsigned)(model.depth+1),model.page.revision,model.page.generation);
    else snprintf(line,sizeof line,"%s",query_ok?"Registry/clock unavailable":"Invalid search (use #1..#512)");
    set_text(status,line);
    set_text(mode_label,model.id&&query_ok?"ID":contains?"Contains":"Exact first");
    enable(prev,ok&&model.depth>0);enable(next,ok&&model.page.has_more);
    const gmr_directory_row_t *detail=NULL;
    if(!ok||selection_revision!=model.page.revision)selected=0;
    for(size_t i=0;i<GMR_EXPLORER_ROWS;i++){
        if(!ok||i>=model.page.written){lv_obj_add_flag(buttons[i],LV_OBJ_FLAG_HIDDEN);continue;}
        const gmr_directory_row_t *row=&model.rows[i];
        lv_obj_remove_flag(buttons[i],LV_OBJ_FLAG_HIDDEN);
        snprintf(line,sizeof line,"#%" PRIu32 " %s",row->descriptor.handle,
                 row->descriptor.display_name[0]?row->descriptor.display_name:row->descriptor.name);
        set_text(names[i],line);
        char value[128];gmr_explorer_value(row,value,sizeof value);
        snprintf(line,sizeof line,"%s | %.96s",gmr_explorer_quality(row->sample.quality),value);
        set_text(values[i],line);
        lv_obj_set_style_text_color(values[i],lv_color_hex(row->sample.quality==GMR_VALID?GREEN:MUTED),0);
        if(selected==row->descriptor.handle)detail=row;
        lv_obj_set_style_bg_color(buttons[i],lv_color_hex(selected==row->descriptor.handle?0x28516A:BORDER),0);
    }
    if(!detail)selected=0;
    render_detail(detail);
}
static void link_summary_text(unsigned layer,const char *name,bool known,bool online,
                              const char *offline)
{
    const hmi_diag_status_t *s=&health_snapshot.status;
    const uint64_t since=health_snapshot.links.since_ms[layer];
    char text[80],duration[32];
    if(!known)snprintf(text,sizeof text,"%s   --",name);
    else if(online && layer==HMI_LINK_WIFI && s->wifi_rssi && s->wifi_channel)
        snprintf(text,sizeof text,"Wi-Fi   Ch %u   %" PRId32 " dBm",(unsigned)s->wifi_channel,s->wifi_rssi);
    else{
        hmi_diag_duration(s->uptime_ms>=since?s->uptime_ms-since:0,duration);
        snprintf(text,sizeof text,"%s   %s  %s",name,online?"Up":offline,duration);
    }
    lv_obj_t *l=link_summary[layer];
    set_text(l,text);
    const lv_color_t color=lv_color_hex(!known?MUTED:online?GREEN:WARN);
    if(!lv_color_eq(lv_obj_get_style_text_color(l,0),color))lv_obj_set_style_text_color(l,color,0);
}
static void create_links(void)
{
    link_panel=box(root,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_width(link_panel,lv_pct(100));lv_obj_set_flex_grow(link_panel,1);
    lv_obj_t *summary=box(link_panel,LV_FLEX_FLOW_ROW);
    lv_obj_set_size(summary,lv_pct(100),LV_SIZE_CONTENT);
    for(unsigned i=0;i<3;i++){
        lv_obj_t *l=link_summary[i]=label(summary,"",MUTED);
        lv_obj_set_width(l,0);lv_obj_set_flex_grow(l,1);
        lv_obj_set_style_text_align(l,LV_TEXT_ALIGN_CENTER,0);
        lv_obj_set_style_bg_color(l,lv_color_hex(BG),0);lv_obj_set_style_bg_opa(l,LV_OPA_COVER,0);
        lv_obj_set_style_pad_ver(l,10,0);lv_obj_set_style_radius(l,6,0);
    }
    link_header=label(link_panel,"",MUTED);
    link_list=box(link_panel,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_width(link_list,lv_pct(100));lv_obj_set_flex_grow(link_list,1);
    lv_obj_add_flag(link_list,LV_OBJ_FLAG_SCROLLABLE);lv_obj_set_scroll_dir(link_list,LV_DIR_VER);
}
static lv_obj_t *new_link_row(void)
{
    lv_obj_t *r=box(link_list,LV_FLEX_FLOW_ROW);
    lv_obj_set_size(r,lv_pct(100),38);
    lv_obj_set_flex_align(r,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_bg_color(r,lv_color_hex(BG),0);
    const int widths[]={164,100,116,0};
    for(unsigned j=0;j<4;j++){
        lv_obj_t *l=label(r,"",j==1?TEXT:MUTED);
        lv_obj_set_width(l,widths[j]);
        if(!widths[j])lv_obj_set_flex_grow(l,1);
        lv_label_set_long_mode(l,LV_LABEL_LONG_DOT);
    }
    return r;
}
static void render_links(void)
{
    const hmi_diag_status_t *s=&health_snapshot.status;
    const bool known=health_known&&s->comm_known&&s->uptime_known;
    const bool mqtt=known&&s->transport==HMI_DIAG_MQTT;
    link_summary_text(HMI_LINK_WIFI,"Wi-Fi",mqtt,s->wifi_ready,"No IP");
    link_summary_text(HMI_LINK_BROKER,"MQTT",mqtt,s->wifi_ready&&s->mqtt_connected,"Down");
    link_summary_text(HMI_LINK_SOURCE,"Source",known&&s->transport!=HMI_DIAG_NO_TRANSPORT&&
        s->source!=HMI_DIAG_SOURCE_UNKNOWN,s->source==HMI_DIAG_SOURCE_ALIVE,
        s->source==HMI_DIAG_SOURCE_NO_DATA?"Waiting":"Stale");
    char header[120];
    const unsigned count=health_known?health_snapshot.links.count:0;
    snprintf(header,sizeof header,"This boot    /    %s    /    Newest first    /    Wi-Fi restarts  %" PRIu32,
        s->utc_ms>0?"UTC (MM-DD)":"+ uptime",s->radio_restarts);
    set_text(link_header,count?header:"No link history yet");
    const unsigned rows=lv_obj_get_child_count(link_list);
    for(unsigned i=0;i<count || i<rows;i++){
        lv_obj_t *r=i<rows?lv_obj_get_child(link_list,i):new_link_row();
        if(i>=count){lv_obj_add_flag(r,LV_OBJ_FLAG_HIDDEN);continue;}
        if(lv_obj_has_flag(r,LV_OBJ_FLAG_HIDDEN))lv_obj_remove_flag(r,LV_OBJ_FLAG_HIDDEN);
        const hmi_diag_link_event_t *e=&health_snapshot.links.events[i];
        hmi_diag_link_row_t line;
        hmi_diag_format_link(s,e,&line);
        set_text(lv_obj_get_child(r,0),line.time);
        set_text(lv_obj_get_child(r,1),line.layer);
        lv_obj_t *state=lv_obj_get_child(r,2);
        set_text(state,line.state);
        const lv_color_t color=lv_color_hex(e->kind==HMI_LINK_UP?GREEN:e->kind==HMI_LINK_WAITING?MUTED:WARN);
        if(!lv_color_eq(lv_obj_get_style_text_color(state,0),color))lv_obj_set_style_text_color(state,color,0);
        set_text(lv_obj_get_child(r,3),line.note);
    }
}
static void refresh(int direction)
{
    diagnostics_request_details(diagnostics_global(),show_health&&lv_obj_is_visible(root));
    health_known=diagnostics_snapshot(diagnostics_global(),&health_snapshot)==HMI_DIAG_OK;
    if(show_links){render_links();return;}
    if(show_health){
        const bool formatted=health_known&&
            hmi_diag_format_status(&health_snapshot,health_buffer,sizeof health_buffer);
        set_text(health_text,formatted?health_buffer:"Diagnostics unavailable");
        const size_t count=hmi_dtc_history_rows(diagnostic_core_global(),history_rows);
        const bool ok=hmi_diag_format_history(history_rows,count,hmi_dtc_history_available(),
                                              history_buffer,sizeof history_buffer);
        set_text(history_text,ok?history_buffer:"DTC history unavailable");
        return;
    }
    uint64_t now=0;
    if(!query_ok||!clock_ms||!clock_ms(&now)){
        latest_status=GMR_BAD_ARGUMENT;render();return;
    }
    gmr_t *r=gmr_global();
    if(direction>0)latest_status=gmr_explorer_next(&model,r,now);
    else if(direction<0)latest_status=gmr_explorer_previous(&model,r,now);
    else latest_status=gmr_explorer_refresh(&model,r,now);
    render();
}
static void changed(lv_event_t *event)
{
    (void)event;
    selected=0;
    query_ok=gmr_explorer_query(&model,lv_textarea_get_text(query),contains);
    product_ui_note_input();refresh(0);
}
static void toggle_panel(lv_event_t *event)
{
    const bool links=lv_event_get_user_data(event)!=NULL;
    show_health=!links&&!show_health;
    show_links=links&&!show_links;
    hide_keyboard();
    if(show_links&&!link_panel)create_links();
    if(link_panel){
        if(show_links)lv_obj_remove_flag(link_panel,LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(link_panel,LV_OBJ_FLAG_HIDDEN);
    }
    set_text(link_button_label,show_links?"GMR Explorer":"Link history");
    set_text(health_button_label,show_health?"GMR Explorer":"System health");
    lv_obj_t *explorer_widgets[]={query,mode,status,panels};
    for(size_t i=0;i<sizeof explorer_widgets/sizeof explorer_widgets[0];i++){
        if(show_health||show_links)lv_obj_add_flag(explorer_widgets[i],LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(explorer_widgets[i],LV_OBJ_FLAG_HIDDEN);
    }
    if(show_health)lv_obj_remove_flag(health_panel,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(health_panel,LV_OBJ_FLAG_HIDDEN);
    product_ui_note_input();
    refresh(0);
}
static void toggle_mode(lv_event_t *event)
{
    (void)event;
    contains=!contains;changed(NULL);
}
static void page_move(lv_event_t *event)
{
    const int *direction=lv_event_get_user_data(event);
    hide_keyboard();selected=0;product_ui_note_input();refresh(*direction);
}
static void select_row(lv_event_t *event)
{
    const size_t i=(size_t)(uintptr_t)lv_event_get_user_data(event);
    if(!query_ok||latest_status!=GMR_OK||i>=model.page.written)return;
    const gmr_handle_t h=model.rows[i].descriptor.handle;
    selected=selected==h?0:h;selection_revision=model.page.revision;
    hide_keyboard();product_ui_note_input();render();
}
static void show_keyboard(lv_event_t *event)
{
    (void)event;hmi_split_keyboard_show(&keyboard,query);product_ui_note_input();
}
static void touch_test(lv_event_t *event)
{
    static unsigned taps;
    lv_obj_t *l=lv_obj_get_child(lv_event_get_current_target(event),0);
    lv_label_set_text_fmt(l,"Taps: %u",++taps);
    product_ui_note_input();
}
void gmr_explorer_view_close_details(void)
{
    if(!root)return;
    diagnostics_request_details(diagnostics_global(),false);
    hide_keyboard();selected=0;dirty=true;render();
}
void gmr_explorer_view_update(uint32_t tick)
{
    if(!root)return;
    if(!dirty&&(uint32_t)(tick-last_tick)<1000u)return;
    dirty=false;last_tick=tick;refresh(0);
}
void gmr_explorer_view_create(lv_obj_t *parent,bool (*clock)(uint64_t *))
{
    static const int back=-1,forward=1;
    gmr_explorer_init(&model);clock_ms=clock;
    root=box(parent,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_width(root,lv_pct(100));lv_obj_set_flex_grow(root,1);
    lv_obj_t *toolbar=box(root,LV_FLEX_FLOW_ROW);
    lv_obj_set_size(toolbar,lv_pct(100),LV_SIZE_CONTENT);
    query=lv_textarea_create(toolbar);
    lv_obj_set_height(query,40);lv_obj_set_width(query,0);lv_obj_set_flex_grow(query,1);
    lv_textarea_set_one_line(query,true);lv_textarea_set_max_length(query,GMR_NAME_CAP-1);
    lv_textarea_set_placeholder_text(query,"Name, group or #ID");
    mode=button(toolbar,"Exact first",116,toggle_mode,NULL);
    mode_label=lv_obj_get_child(mode,0);
    lv_obj_t *health_button=button(toolbar,"System health",140,toggle_panel,NULL);
    health_button_label=lv_obj_get_child(health_button,0);
    lv_obj_t *links=button(toolbar,"Link history",140,toggle_panel,&link_panel);
    link_button_label=lv_obj_get_child(links,0);
    button(toolbar,"Taps: 0",94,touch_test,NULL);
    status=label(root,"Registry unavailable",MUTED);
    lv_obj_set_width(status,lv_pct(100));
    panels=box(root,LV_FLEX_FLOW_ROW);
    lv_obj_set_width(panels,lv_pct(100));lv_obj_set_flex_grow(panels,1);
    lv_obj_t *left=box(panels,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_size(left,lv_pct(43),lv_pct(100));
    lv_obj_t *paging=box(left,LV_FLEX_FLOW_ROW);
    lv_obj_set_size(paging,lv_pct(100),LV_SIZE_CONTENT);
    prev=button(paging,"Prev",86,page_move,(void *)&back);
    next=button(paging,"Next",86,page_move,(void *)&forward);
    lv_obj_t *list=box(left,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_width(list,lv_pct(100));lv_obj_set_flex_grow(list,1);
    lv_obj_add_flag(list,LV_OBJ_FLAG_SCROLLABLE);lv_obj_set_scroll_dir(list,LV_DIR_VER);
    for(size_t i=0;i<GMR_EXPLORER_ROWS;i++){
        buttons[i]=lv_button_create(list);
        lv_obj_set_size(buttons[i],lv_pct(100),54);
        lv_obj_set_style_pad_all(buttons[i],4,0);
        lv_obj_set_flex_flow(buttons[i],LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_gap(buttons[i],2,0);
        names[i]=label(buttons[i],"",TEXT);values[i]=label(buttons[i],"",MUTED);
        lv_obj_set_width(names[i],lv_pct(100));lv_obj_set_width(values[i],lv_pct(100));
        lv_label_set_long_mode(names[i],LV_LABEL_LONG_DOT);lv_label_set_long_mode(values[i],LV_LABEL_LONG_DOT);
        lv_obj_add_event_cb(buttons[i],select_row,LV_EVENT_CLICKED,(void *)(uintptr_t)i);
    }
    lv_obj_t *right=box(panels,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_width(right,0);lv_obj_set_flex_grow(right,1);lv_obj_set_height(right,lv_pct(100));
    lv_obj_add_flag(right,LV_OBJ_FLAG_SCROLLABLE);lv_obj_set_scroll_dir(right,LV_DIR_VER);
    details=label(right,"Select an entity",TEXT);lv_obj_set_width(details,lv_pct(100));
    lv_label_set_long_mode(details,LV_LABEL_LONG_WRAP);
    health_panel=box(root,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_width(health_panel,lv_pct(100));lv_obj_set_flex_grow(health_panel,1);
    lv_obj_add_flag(health_panel,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(health_panel,LV_DIR_VER);
    health_text=label(health_panel,"Diagnostics unavailable",TEXT);
    lv_obj_set_width(health_text,lv_pct(100));
    lv_label_set_long_mode(health_text,LV_LABEL_LONG_WRAP);
    history_text=label(health_panel,"DTC history",TEXT);
    lv_obj_set_width(history_text,lv_pct(100));
    lv_label_set_long_mode(history_text,LV_LABEL_LONG_WRAP);
    lv_obj_add_flag(health_panel,LV_OBJ_FLAG_HIDDEN);
    show_health=false;show_links=false;link_panel=NULL;
    hmi_split_keyboard_create(&keyboard,root,176);
    lv_obj_add_event_cb(query,changed,LV_EVENT_VALUE_CHANGED,NULL);
    lv_obj_add_event_cb(query,show_keyboard,LV_EVENT_CLICKED,NULL);
    hide_keyboard();refresh(0);
}


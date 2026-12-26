#include "cabinet_overview.h"
#include "cabinet_widgets.h"
#include "cabinet_relay.h"
#include "cabinet_details.h"
#include "cabinet_store.h"
#include "cabinet_identity.h"
#include "gmr_cabinet.h"
#include "hmi_split_keyboard.h"
#include "product_ui.h"
#include "sdkconfig.h"
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#else
#define EXT_RAM_BSS_ATTR
#endif
#include <stdio.h>
#include "cabinet_latin.inc"

#if defined(HMI_CABINET_FILE)
#include HMI_CABINET_FILE
#endif

enum { NORMAL=5, EXPANDED=8, ROW=49, SLOTS=EXPANDED+1, LIST_X=196, LIST_W=584 };
typedef enum { PICK_NONE, PICK_TYPE, PICK_ROOM, PICK_BRANCH } picker_t;
typedef struct {
    lv_obj_t *button,*image,*id,*name,*address,*location,*branch,*upstream;
    size_t index;
    lv_obj_t *led;
    cab_indication_t state;
} result_t;

/* Only the GUI uses this workspace for filtering and branch indexing.
 * Keep the widget state internal and use external BSS for the index when available. */
static EXT_RAM_BSS_ATTR uint16_t row_order[CAB_MAX_RECORDS];

static struct {
    lv_obj_t *root,*graph,*panel,*query,*clear,*type,*room,*scope_btn,*range,*expand,*list,*end;
    lv_obj_t *footer,*status,*warning,*empty,*reset;
    result_t rows[SLOTS];
    cab_scope_t scope;
    size_t bound;
    bool binding,quiet;
    hmi_split_keyboard_t keyboard;
    hmi_popup_t popup;
    cab_display_data_t data;
    const cab_catalog_t *site;
    size_t selected,offset,total,room_index,choice_offset;
    unsigned filter;
    picker_t picker;
    bool expanded;
    bool map_valid,scrolling;
    uint32_t map_id,filter_revision,last_scroll;
} ui;
lv_font_t cab_font12,cab_font14,cab_font16;

static const char *const groups[CAB_F_COUNT]={
    "All types","Inputs","Outputs","Relays","RCD","Breakers","Metered","Unmetered",
    "Lighting","Motors","Warnings","Spare","Address only","Linked inputs","Issues"
};

static void render_rows(bool follow);
static void arrange(bool follow);
static void filter_branch(cab_scope_t scope);

static void refresh_graph(void)
{
    cabinet_power_clear();
    hmi_popup_close(&ui.popup);
    if(ui.site){
        const cab_record_t *row=ui.selected<ui.site->count?ui.site->rows+ui.selected:NULL;
        if((row && (row->relay || row->breaker || row->voltage)) || (!row && ui.scope.id)){
            cabinet_power_draw(ui.graph,&ui.popup,ui.site,&ui.data,row,ui.scope,filter_branch);
            return;
        }
        if(!row){
            lv_obj_clean(ui.graph);
            lv_obj_t *hint=cab_text(ui.graph,0,56,780,"Select a row to trace its circuit",&cab_font16,MUTED);
            lv_obj_set_style_text_align(hint,LV_TEXT_ALIGN_CENTER,0);
            return;
        }
    }
    cabinet_graph_draw(ui.graph,ui.site,&ui.data,ui.selected,&ui.popup);
}

static lv_obj_t *tool(lv_obj_t *p,int x,int y,int width,const char *label,lv_event_cb_t cb,void *arg)
{
    lv_obj_t *button=cab_box(p,x,y,width,44,PANEL);
    cab_click(button,cb,arg);
    lv_obj_t *caption=cab_text(button,3,0,width-6,label,&cab_font14,TEXT);
    lv_obj_set_style_text_align(caption,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_center(caption);
    return button;
}

static void caption(lv_obj_t *button,const char *text,bool active)
{
    lv_label_set_text(lv_obj_get_child(button,0),text);
    lv_obj_set_style_bg_color(button,lv_color_hex(active?FOCUS:PANEL),0);
    lv_obj_set_style_text_color(lv_obj_get_child(button,0),lv_color_hex(active?IRIS:TEXT),0);
}

static void enable(lv_obj_t *o,bool enabled)
{
    if(enabled)lv_obj_remove_state(o,LV_STATE_DISABLED);
    else lv_obj_add_state(o,LV_STATE_DISABLED);
    lv_obj_set_style_opa(o,enabled?LV_OPA_COVER:LV_OPA_50,0);
}

static size_t count(void)
{
    return ui.site?ui.site->count:ui.data.inventory?ui.data.inventory->asset_count:0;
}

static const char *room_name(size_t n)
{
    if(!n || !ui.site)return "All rooms";
    const char *name=ui.site->rooms[n-1];
    return *name?name:"Unspecified";
}

static int rank(size_t i,const char *q)
{
    if(!ui.site)return cab_match(ui.data.inventory->assets+i,q,(cab_type_t)ui.filter);
    const cab_record_t *v=ui.site->rows+i;
    if(ui.scope.id && !cab_under(v,ui.scope))return 0;
    const char *room=ui.room_index?ui.site->rooms[ui.room_index-1]:NULL;
    return cab_filter(v,(cab_filter_t)ui.filter,room)?cab_rank(v,q):0;
}

static unsigned capacity(void)
{
    return ui.picker || (ui.expanded && !ui.keyboard.field)?EXPANDED:NORMAL;
}

static cab_indication_t indication(const gmr_cabinet_output_t *s,unsigned slot,uint16_t relay)
{
    const unsigned bit=1u<<slot;
    if(!relay || s->ids[slot]!=relay || !(s->valid&bit))return CAB_WAITING;
    return s->on&bit?CAB_ON:CAB_OFF;
}

static void row_led(result_t *row,cab_indication_t state)
{
    if(row->state==state)return;
    row->state=state;
    cab_visible(row->led,state!=CAB_WAITING);
    if(state!=CAB_WAITING)
        lv_obj_set_style_bg_color(row->led,lv_color_hex(state==CAB_ON?0x55fa92:BG),0);
}

/* The GUI thread owns all pointers. Only numeric identities cross into GMR. */
void cabinet_overview_sync(bool active,uint64_t now_ms)
{
    gmr_cabinet_view_t v={0};
    v.map_id=ui.map_id;
    if(active && ui.site && ui.map_valid){
        v.flags=GMR_CABINET_ACTIVE;
        v.filter_revision=ui.filter_revision;
        if(ui.expanded)v.flags|=GMR_CABINET_EXPANDED;
        const cab_record_t *popup=cabinet_popup_relay(&ui.popup);
        if(popup){
            v.ids[0]=cab_relay_number(popup->relay);
            if(v.ids[0])v.flags|=GMR_CABINET_POPUP;
        }else if(ui.selected<ui.site->count){
            v.ids[0]=cab_relay_number(ui.site->rows[ui.selected].relay);
        }
        /* Blank recycled list positions during a drag. A delayed response must
         * never be displayed on the replacement row. */
        if(ui.scrolling && lv_tick_get()-ui.last_scroll>=150)ui.scrolling=false;
        if(!ui.picker && !ui.scrolling){
            const int32_t y=lv_obj_get_scroll_y(ui.list);
            const unsigned rows=capacity()+((y>0 && y%ROW!=0)?1u:0u);
            for(unsigned i=0;i<rows && ui.offset+i<ui.total;++i){
                const cab_record_t *r=ui.site->rows+row_order[ui.offset+i];
                v.ids[i+1]=cab_relay_number(r->relay);
            }
        }
    }
    const bool ok=gmr_cabinet_publish(&v,now_ms);
    if(!ui.site || ui.data.simulated)return;
    gmr_cabinet_output_t s={0};
    if(ok && v.flags)(void)gmr_cabinet_sample(now_ms,&s);
    cabinet_power_indicate(v.ids[0],indication(&s,0,v.ids[0]));
    for(unsigned i=0;i<SLOTS;i++){
        result_t *row=ui.rows+(ui.offset+i)%SLOTS;
        const uint16_t id=v.ids[i+1];
        const bool same=id && row->index<ui.site->count &&
            cab_relay_number(ui.site->rows[row->index].relay)==id;
        row_led(row,same?indication(&s,i+1,id):CAB_WAITING);
    }
}

static void style_row(result_t *slot,bool focus,uint32_t color)
{
    lv_obj_set_style_bg_color(slot->button,lv_color_hex(focus?FOCUS:CARD),0);
    lv_obj_set_style_border_side(slot->button,focus?LV_BORDER_SIDE_LEFT:LV_BORDER_SIDE_BOTTOM,0);
    lv_obj_set_style_border_width(slot->button,focus?3:1,0);
    lv_obj_set_style_border_color(slot->button,lv_color_hex(focus?IRIS:BORDER),0);
    lv_obj_set_style_text_color(slot->id,lv_color_hex(color),0);
}

static void bind(result_t *slot,size_t i)
{
    const char *id,*address,*name,*location;
    uint32_t color=TEXT;
    cab_icon_t icon;
    if(ui.site){
        const cab_record_t *v=ui.site->rows+i;
        id=v->id;
        address=v->relay?v->address:v->input?"Input":v->breaker?v->fid:"Output";
        name=v->name;
        location=v->warning?"!  Warning":v->address_only?"Load not documented":v->location;
        icon=v->input?CI_INPUT:v->meter && !v->relay?CI_METER:v->icon;
        if(v->warning)color=RED;
        else if(v->note)color=GOLD;
    }else{
        const cab_asset_t *a=ui.data.inventory->assets+i;
        id=a->label;address=cab_type_label(a->type);
        name=a->alias?a->alias:a->label;
        location=a->location;
        icon=cab_asset_icon(a->type);
    }
    slot->index=i;
    const bool focus=i==ui.selected;
    style_row(slot,focus,color);
    cabinet_picture(slot->image,icon,24,24,36);
    lv_label_set_text(slot->id,id);
    lv_label_set_text(slot->address,address?address:"");
    lv_label_set_text(slot->name,name);
    lv_label_set_text(slot->location,location?location:"");
    if(ui.site){
        const cab_record_t *v=ui.site->rows+i;
        lv_label_set_text(slot->branch,v->breaker?v->breaker:v->voltage?v->voltage:"");
        if(v->fid || v->phase)
            lv_label_set_text_fmt(slot->upstream,"%s  %s",v->phase?v->phase:"?",v->fid?v->fid:"");
        else lv_label_set_text(slot->upstream,"");
    }else{
        lv_label_set_text(slot->branch,"");
        lv_label_set_text(slot->upstream,"");
    }
    lv_obj_set_style_text_color(slot->name,lv_color_hex(color),0);
    lv_obj_set_style_text_color(slot->location,lv_color_hex(color==TEXT?MUTED:color),0);
}

/* Reuse the result index while picking a branch. Each bit marks the
 * first row carrying that identifier at the corresponding stage. */
static const struct {cab_icon_t kind;const char *name;} levels[]={
    {CI_PHASE,"Phase"},{CI_RCD,"RCD"},{CI_BREAKER,"Breaker"},{CI_METER,"Meter"},{CI_SUPPLY,"Supply"}
};
#define LEVELS (sizeof levels/sizeof levels[0])

static size_t index_branches(void)
{
    size_t entries=0;
    memset(row_order,0,sizeof row_order);
    for(size_t k=0;k<LEVELS;k++){
        for(size_t i=0;i<ui.site->count;i++){
            const cab_record_t *r=ui.site->rows+i;
            cab_scope_t s={levels[k].kind,cab_key(r,levels[k].kind)};
            if(!s.id || r->input)continue;
            size_t j=0;
            while(j<i && !((row_order[j]&(1u<<k)) && cab_under(ui.site->rows+j,s)))j++;
            if(j==i){row_order[i]|=1u<<k;entries++;}
        }
    }
    return entries;
}

static cab_scope_t branch_at(size_t pos,const char **name)
{
    for(size_t k=0;k<LEVELS;k++)for(size_t i=0;i<ui.site->count;i++){
        if(!(row_order[i]&(1u<<k)))continue;
        if(pos){pos--;continue;}
        if(name)*name=levels[k].name;
        return (cab_scope_t){levels[k].kind,cab_key(ui.site->rows+i,levels[k].kind)};
    }
    return (cab_scope_t){0};
}

static void choice(result_t *slot,size_t index)
{
    if(ui.picker==PICK_BRANCH){
        const char *label="";
        const cab_scope_t s=branch_at(index,&label);
        unsigned outputs=0;
        for(size_t i=0;i<ui.site->count;i++)outputs+=cab_under(ui.site->rows+i,s);
        slot->index=index;
        style_row(slot,false,TEXT);
        lv_obj_set_style_text_color(slot->name,lv_color_hex(TEXT),0);
        lv_label_set_text_fmt(slot->name,"%s    %s",label,s.id);
        cab_visible(slot->branch,true);
        lv_obj_set_y(slot->branch,15);
        lv_label_set_text_fmt(slot->branch,"%u output%s",outputs,outputs==1?"":"s");
        return;
    }
    bool room=ui.picker==PICK_ROOM;
    const char *s=room?room_name(index):ui.site?groups[index]:cab_type_label((cab_type_t)index);
    slot->index=index;
    style_row(slot,index==(room?ui.room_index:ui.filter),TEXT);
    lv_obj_set_style_text_color(slot->name,lv_color_hex(TEXT),0);
    lv_label_set_text(slot->name,s);
}

/* Recycle only the visible rows and the one partly in view. The invisible
 * end marker supplies LVGL with the height of the whole filtered inventory. */
static void paint_rows(size_t start)
{
    if(ui.bound==start)return;
    const bool choosing=ui.picker!=PICK_NONE;
    const size_t previous=ui.bound;
    ui.bound=start;
    for(size_t n=0;n<SLOTS;n++){
        const size_t pos=start+n;
        result_t *slot=ui.rows+pos%SLOTS;
        const bool show=pos<ui.total && n<=capacity();
        if(previous!=SIZE_MAX && show && pos>=previous && pos<=previous+capacity())continue;
        row_led(slot,CAB_WAITING);
        cab_visible(slot->button,show);
        if(!show)continue;
        lv_obj_set_y(slot->button,(int32_t)pos*ROW);
        cab_visible(slot->image,!choosing);
        cab_visible(slot->id,!choosing);
        cab_visible(slot->address,!choosing);
        cab_visible(slot->location,!choosing);
        lv_obj_set_y(slot->branch,5);
        cab_visible(slot->branch,!choosing);
        cab_visible(slot->upstream,!choosing);
        lv_obj_set_pos(slot->name,choosing?18:136,choosing?15:5);
        lv_obj_set_width(slot->name,choosing?536:335);
        if(choosing)choice(slot,pos);
        else bind(slot,row_order[pos]);
    }
    const size_t end=start+capacity()<ui.total?start+capacity():ui.total;
    if(ui.total)lv_label_set_text_fmt(ui.range,"%u-%u / %u",(unsigned)start+1,(unsigned)end,(unsigned)ui.total);
    else lv_label_set_text(ui.range,"0 results");
}

static void scroll_list(lv_event_t *event)
{
    if(ui.binding)return;
    const int32_t y=lv_obj_get_scroll_y(ui.list);
    const bool end=lv_event_get_code(event)==LV_EVENT_SCROLL_END;
    ui.scrolling=!end;
    ui.last_scroll=lv_tick_get();
    size_t pos=y>0?(size_t)(y+(end?ROW/2:0))/ROW:0;
    pos=cab_start(pos,capacity(),ui.total);
    if(ui.picker)ui.choice_offset=pos;
    else ui.offset=pos;
    if(end && y!=(int32_t)pos*ROW){
        ui.binding=true;
        lv_obj_scroll_to_y(ui.list,(int32_t)pos*ROW,LV_ANIM_OFF);
        ui.binding=false;
    }
    if(ui.bound!=pos)product_ui_note_input();
    paint_rows(pos);
}

static void render_rows(bool follow)
{
    ui.scrolling=false;
    ++ui.filter_revision;
    const unsigned step=capacity();
    const char *q=lv_textarea_get_text(ui.query);
    const bool choosing=ui.picker!=PICK_NONE;
    size_t *start=choosing?&ui.choice_offset:&ui.offset;
    size_t index=SIZE_MAX;
    ui.total=0;
    if(ui.picker==PICK_BRANCH)ui.total=index_branches();
    else if(choosing)ui.total=ui.picker==PICK_ROOM?ui.site->room_count+1:
        ui.site?(size_t)CAB_F_COUNT:(size_t)CAB_LOAD+1;
    else{
        for(int score=2;score>=1;score--)for(size_t i=0;i<count();i++){
            if(rank(i,q)!=score)continue;
            if(ui.selected==i)index=ui.total;
            row_order[ui.total++]=(uint16_t)i;
        }
        if(index==SIZE_MAX)ui.selected=SIZE_MAX;
        else if(follow && (index<*start || index>=*start+step))*start=index;
    }
    *start=cab_start(*start,step,ui.total);
    ui.binding=true;
    lv_obj_stop_scroll_anim(ui.list);
    ui.bound=SIZE_MAX;
    for(unsigned i=0;i<SLOTS;i++)cab_visible(ui.rows[i].button,false);
    lv_obj_set_height(ui.list,step*ROW);
    lv_obj_set_y(ui.end,ui.total?(int32_t)ui.total*ROW-1:0);
    paint_rows(*start);
    lv_obj_update_layout(ui.list);
    lv_obj_scroll_to_y(ui.list,(int32_t)*start*ROW,LV_ANIM_OFF);
    ui.binding=false;
    bool graph_visible=!choosing && !ui.expanded && !ui.keyboard.field;
    cab_visible(ui.graph,graph_visible);
    if(graph_visible)refresh_graph();
    caption(ui.type,ui.site?groups[ui.filter]:cab_type_label((cab_type_t)ui.filter),
            ui.filter || ui.picker==PICK_TYPE);
    caption(ui.room,room_name(ui.room_index),ui.room_index || ui.picker==PICK_ROOM);
    caption(ui.expand,choosing?"Close":step==EXPANDED?"Graph":"Expand",step==EXPANDED);
    char path[64]="All branches";
    if(ui.scope.id)snprintf(path,sizeof path,"%s    " LV_SYMBOL_CLOSE,ui.scope.id);
    caption(ui.scope_btn,path,ui.scope.id || ui.picker==PICK_BRANCH);
    enable(ui.scope_btn,ui.site!=NULL);
    enable(ui.room,ui.site && ui.site->room_count);
    enable(ui.type,count()!=0);
    enable(ui.expand,count()!=0);
    cab_visible(ui.clear,*q!=0);
    cab_visible(ui.empty,!ui.total);
    lv_label_set_text(ui.empty,ui.picker==PICK_BRANCH?"No documented branches":count()?"No matching components":"No inventory to search");
}

static void arrange(bool follow)
{
    bool typing=ui.keyboard.field!=NULL;
    bool full=ui.picker || ui.expanded || typing;
    cab_visible(ui.footer,!typing);
    lv_obj_set_pos(ui.panel,10,full?(typing?0:6):148);
    lv_obj_set_height(ui.panel,capacity()*ROW);
    render_rows(follow);
}

static void clear_query(void)
{
    ui.quiet=true;
    lv_textarea_set_text(ui.query,"");
    ui.quiet=false;
}

static void filter_branch(cab_scope_t scope)
{
    ui.scope=scope;
    ui.picker=PICK_NONE;
    ui.expanded=false;
    ui.room_index=ui.filter=ui.offset=0;
    if(scope.kind!=CI_RELAY)ui.selected=SIZE_MAX;
    clear_query();
    arrange(false);
}

static void choose(lv_event_t *event)
{
    product_ui_note_input();
    result_t *slot=lv_event_get_user_data(event);
    hmi_split_keyboard_hide(&ui.keyboard);
    if(ui.picker==PICK_BRANCH){
        filter_branch(branch_at(slot->index,NULL));
        return;
    }
    if(ui.picker){
        if(ui.picker==PICK_TYPE)ui.filter=(unsigned)slot->index;
        else ui.room_index=slot->index;
        ui.picker=PICK_NONE;
        ui.offset=0;
    }else{
        ui.selected=slot->index;
        ui.expanded=false;
    }
    arrange(true);
}

enum { EXPAND, FILTER, ROOM, CLEAR, RESET, WARNINGS, UNSCOPE };
static void action(lv_event_t *e)
{
    product_ui_note_input();
    const intptr_t cmd=(intptr_t)lv_event_get_user_data(e);
    if(cmd==CLEAR){
        lv_textarea_set_text(ui.query,"");
        return;
    }
    if(cmd==EXPAND){
        if(!ui.picker)ui.expanded=ui.keyboard.field || !ui.expanded;
        ui.picker=PICK_NONE;
    }else if(cmd==FILTER || cmd==ROOM || (cmd==UNSCOPE && !ui.scope.id && ui.site)){
        picker_t next_pick=cmd==FILTER?PICK_TYPE:cmd==ROOM?PICK_ROOM:PICK_BRANCH;
        ui.picker=ui.picker==next_pick?PICK_NONE:next_pick;
        ui.choice_offset=0;
    }else{
        ui.scope=(cab_scope_t){0};
        ui.offset=0;
        ui.picker=PICK_NONE;
        if(cmd!=UNSCOPE){
            ui.filter=cmd==WARNINGS && ui.filter!=CAB_F_WARNING?CAB_F_WARNING:0;
            ui.room_index=0;
            clear_query();
        }
    }
    hmi_split_keyboard_hide(&ui.keyboard);
    arrange(false);
}

static void query_changed(lv_event_t *e)
{
    (void)e;
    if(ui.quiet)return;
    product_ui_note_input();
    ui.offset=0;
    render_rows(false);
}

static void show_keyboard(lv_event_t *e)
{
    (void)e;
    if(!count())return;
    product_ui_note_input();
    ui.picker=PICK_NONE;
    hmi_split_keyboard_show(&ui.keyboard,ui.query);
    arrange(false);
}

static void keyboard_done(lv_event_t *e)
{
    (void)e;
    if(!ui.keyboard.field)arrange(true);
}

void cabinet_overview_close_details(void)
{
    if(!ui.root)return;
    hmi_popup_close(&ui.popup);
    if(ui.keyboard.field || ui.picker || ui.expanded){
        hmi_split_keyboard_hide(&ui.keyboard);
        ui.picker=PICK_NONE;
        ui.expanded=false;
        arrange(false);
    }
}

static void status(void)
{
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR && !defined(HMI_CABINET_FILE)
    if(ui.site && ui.data.simulated){
        lv_label_set_text(ui.status,"SIMULATION - NOT LIVE     L2  /  F2  /  B2.6      60 relays      READ ONLY");
        lv_obj_set_style_text_color(ui.status,lv_color_hex(GOLD),0);
        cab_visible(ui.warning,false);
        return;
    }
#endif
    if(ui.site){
        size_t warnings=0,inputs=0;
        for(size_t i=0;i<ui.site->count;i++){
            warnings+=ui.site->rows[i].warning!=NULL;
            inputs+=ui.site->rows[i].input;
        }
        lv_label_set_text_fmt(ui.status,"Inventory  %s      %u circuits      %u inputs      %s",
            ui.site->revision,(unsigned)(ui.site->count-inputs),(unsigned)inputs,
            cabinet_relay_port_bound()?"Relay details":"READ ONLY");
        lv_obj_t *title=lv_obj_get_child(ui.warning,0);
        lv_label_set_text_fmt(title,"%u warning%s",(unsigned)warnings,warnings==1?"":"s");
        lv_obj_set_style_text_color(title,lv_color_hex(warnings?RED:MUTED),0);
        enable(ui.warning,warnings!=0);
    }else{
        char temp[28],line[220];
        cab_reading_t t=ui.data.cabinet_temperature;
        if(cab_reading_valid(t,-40,125))snprintf(temp,sizeof temp,"%.1f C",t.value);
        else snprintf(temp,sizeof temp,"%s",t.quality==CAB_STALE?"Stale":"--");
        const cab_inventory_t *inv=ui.data.inventory;
        const char *gateway=ui.data.connection_quality==CAB_VALID?
            (ui.data.connected?"Online":"Offline"):"Unknown";
        snprintf(line,sizeof line,"%s   %s   Gateway %s   %s%s",
            ui.data.simulated?"SIMULATION - NOT LIVE":"READ ONLY",temp,gateway,
            inv?inv->revision:"No inventory",inv && inv->mapping!=CAB_CONFIRMED?" / Unverified":"");
        lv_label_set_text(ui.status,line);
        lv_obj_set_style_text_color(ui.status,lv_color_hex(ui.data.simulated?GOLD:TEXT),0);
    }
    cab_visible(ui.warning,ui.site!=NULL);
}

static void render_data(const cab_display_data_t *data,const cab_catalog_t *site)
{
    if(!ui.root)return;
    const cab_inventory_t *old=ui.data.inventory;
    ui.data=data?*data:(cab_display_data_t){0};
#if !CONFIG_HMI_DEVELOPMENT_SIMULATOR
    if(ui.data.simulated)ui.data=(cab_display_data_t){0};
#endif
    if(!cab_inventory_valid(ui.data.inventory) || ui.data.inventory->asset_count>CAB_MAX_RECORDS)
        ui.data.inventory=NULL;
    const cab_catalog_t *before=ui.site;
    ui.site=ui.data.inventory?NULL:site;
    if(old!=ui.data.inventory || before!=ui.site || !count()){
        ui.map_id=0;
        ui.map_valid=cab_map_identity(ui.site,row_order,&ui.map_id);
        ui.scope=(cab_scope_t){0};
        hmi_popup_close(&ui.popup);
        hmi_split_keyboard_hide(&ui.keyboard);
        ui.offset=ui.filter=ui.room_index=0;
        ui.picker=PICK_NONE;
        ui.expanded=false;
        ui.selected=count()?0:SIZE_MAX;
        clear_query();
        arrange(false);
    }else if(!ui.site && hmi_popup_visible(&ui.popup))cabinet_graph_refresh_popup();
    status();
}

void cabinet_overview_render(const cab_display_data_t *data)
{
#if defined(ESP_PLATFORM) && !CONFIG_HMI_DEVELOPMENT_SIMULATOR
    const cab_catalog_t *uploaded=cab_store_current();
    if(uploaded){
        render_data(data,uploaded);
        return;
    }
#endif
#ifdef HMI_CABINET_FILE
    render_data(data,&site_catalog);
#else
    render_data(data,NULL);
#endif
}

#if CONFIG_HMI_DEVELOPMENT_SIMULATOR && !defined(HMI_CABINET_FILE)
#include "cabinet_bench_relays.inc"
#define V(x) {CAB_VALID,(x)}
static const cab_asset_t assets[]={
    {"sample_p1","L1",NULL,NULL,CAB_PHASE},{"sample_p3","L1/L2/L3",NULL,NULL,CAB_PHASE},
    {"sample_f","FID 1",NULL,NULL,CAB_RCD},{"sample_b","B 2",NULL,NULL,CAB_BREAKER},
    {"sample_r","R150","relay 150",NULL,CAB_RELAY},{"sample_m","M 1","meter","Shared kitchen branch",CAB_METER},
    {"sample_x1","X150","coffee","Kitchen",CAB_LOAD},{"sample_x2","X150A","kettle","Kitchen",CAB_LOAD},
    {"sample_b2","B 3",NULL,NULL,CAB_BREAKER},{"sample_x3","X 2","socket","Hall",CAB_LOAD},
    {"sample_b3","B 4",NULL,NULL,CAB_BREAKER},{"sample_ct","M 2","CT meter","Garage three-phase branch",CAB_METER},
    {"sample_x4","X 3","load","Garage",CAB_LOAD}
};
#define S(id,type) {id,type,CAB_CONFIRMED}
static const cab_step_t a[]={S("sample_p1",CAB_PHASE),S("sample_f",CAB_RCD),S("sample_b",CAB_BREAKER),
    S("sample_m",CAB_METER),S("sample_r",CAB_RELAY),S("sample_x1",CAB_LOAD)};
static const cab_step_t b[]={S("sample_p1",CAB_PHASE),S("sample_f",CAB_RCD),S("sample_b",CAB_BREAKER),
    S("sample_m",CAB_METER),S("sample_r",CAB_RELAY),S("sample_x2",CAB_LOAD)};
static const cab_step_t c[]={S("sample_p1",CAB_PHASE),S("sample_f",CAB_RCD),S("sample_b2",CAB_BREAKER),
    {NULL,CAB_METER,CAB_ABSENT},{NULL,CAB_RELAY,CAB_ABSENT},S("sample_x3",CAB_LOAD)};
static const cab_step_t d[]={S("sample_p3",CAB_PHASE),{NULL,CAB_RCD,CAB_UNKNOWN},S("sample_b3",CAB_BREAKER),
    {NULL,CAB_RELAY,CAB_UNKNOWN},S("sample_x4",CAB_LOAD)};
#undef S
static const cab_meter_link_t ct[]={{"sample_ct","sample_b3",CAB_UNVERIFIED}};
static const cab_branch_t paths[]={
    {"A",a,sizeof a/sizeof a[0],NULL,0,CAB_CONFIRMED},
    {"B",b,sizeof b/sizeof b[0],NULL,0,CAB_CONFIRMED},
    {"C",c,sizeof c/sizeof c[0],NULL,0,CAB_CONFIRMED},
    {"D",d,sizeof d/sizeof d[0],ct,1,CAB_UNVERIFIED}
};
static const cab_inventory_t fixture={"BENCH v1",CAB_UNVERIFIED,assets,sizeof assets/sizeof assets[0],
    paths,sizeof paths/sizeof paths[0]};
static const cab_asset_live_t good[]={
    {.id="sample_r",.relay_quality=CAB_VALID,.relay_on=true},
    {.id="sample_m",.power=V(1240),.voltage=V(231.1),.current=V(5.4),.energy=V(158.2)},
    {.id="sample_ct",.power=V(0),.voltage=V(230),.current=V(0),.energy=V(43)}
};
static const cab_asset_live_t stale[]={
    {.id="sample_r",.relay_quality=CAB_STALE,.relay_on=true},
    {.id="sample_m",.power={CAB_STALE,1240},.energy=V(158.2)}
};
static void bench(unsigned scenario)
{
    cab_display_data_t data={.simulated=true};
    if(scenario==3){
        static const cab_asset_live_t sample={.id="M1",.power=V(428),.voltage=V(230)};
        data.live=&sample;
        data.live_count=1;
        render_data(&data,&relay_example);
        ui.filter=CAB_F_RELAY;
        ui.selected=48;
        arrange(true);
        return;
    }
    if(scenario!=2){
        data.inventory=&fixture;
        data.live=scenario==0?good:stale;
        data.live_count=scenario==0?sizeof good/sizeof good[0]:sizeof stale/sizeof stale[0];
        data.connection_quality=CAB_VALID;data.connected=scenario==0;
        data.cabinet_temperature=scenario==0?(cab_reading_t)V(28.6):(cab_reading_t){CAB_STALE,28.6};
    }
    cabinet_overview_render(&data);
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

static void make_toolbar(void)
{
    lv_obj_t *p=ui.panel;
    ui.query=lv_textarea_create(p);
    lv_textarea_set_one_line(ui.query,true);
    lv_textarea_set_max_length(ui.query,64);
    lv_textarea_set_placeholder_text(ui.query,"Search...");
    lv_obj_set_pos(ui.query,5,3);
    lv_obj_set_size(ui.query,181,44);
    lv_obj_set_style_bg_color(ui.query,lv_color_hex(BG),0);
    lv_obj_set_style_border_color(ui.query,lv_color_hex(BORDER),0);
    lv_obj_set_style_text_color(ui.query,lv_color_hex(TEXT),0);
    lv_obj_set_style_text_font(ui.query,&cab_font14,0);
    lv_obj_set_style_pad_right(ui.query,43,0);
    lv_obj_set_style_text_color(ui.query,lv_color_hex(MUTED),LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_add_event_cb(ui.query,query_changed,LV_EVENT_VALUE_CHANGED,NULL);
    lv_obj_add_event_cb(ui.query,show_keyboard,LV_EVENT_CLICKED,NULL);
    ui.clear=tool(p,144,3,42,LV_SYMBOL_CLOSE,action,(void *)CLEAR);
    ui.scope_btn=tool(p,5,52,181,"All branches",action,(void *)UNSCOPE);
    ui.type=tool(p,5,101,181,"All types",action,(void *)FILTER);
    ui.room=tool(p,5,150,181,"All rooms",action,(void *)ROOM);
    ui.reset=tool(p,5,199,84,"Reset",action,(void *)RESET);
    ui.expand=tool(p,94,199,92,"Expand",action,(void *)EXPAND);
}

static void make_rows(void)
{
    cab_box(ui.panel,190,0,1,EXPANDED*ROW,BORDER);
    ui.list=cab_box(ui.panel,LIST_X,0,LIST_W,NORMAL*ROW,CARD);
    lv_obj_add_flag(ui.list,LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_SCROLL_MOMENTUM);
    lv_obj_remove_flag(ui.list,LV_OBJ_FLAG_SCROLL_ELASTIC|LV_OBJ_FLAG_SCROLL_CHAIN);
    lv_obj_set_scroll_dir(ui.list,LV_DIR_VER);
    lv_obj_set_scrollbar_mode(ui.list,LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_bg_color(ui.list,lv_color_hex(IRIS),LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(ui.list,LV_OPA_70,LV_PART_SCROLLBAR);
    lv_obj_set_style_width(ui.list,5,LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(ui.list,3,LV_PART_SCROLLBAR);
    ui.end=cab_box(ui.list,0,0,1,1,CARD);
    for(unsigned n=0;n<SLOTS;n++){
        result_t *s=ui.rows+n;
        s->button=cab_box(ui.list,0,0,LIST_W-9,ROW,CARD);
        cab_click(s->button,choose,s);
        s->image=lv_image_create(s->button);
        s->led=cab_box(s->button,118,10,9,9,BG);
        lv_obj_set_style_border_width(s->led,1,0);
        lv_obj_set_style_border_color(s->led,lv_color_hex(MUTED),0);
        s->state=CAB_WAITING;
        cab_visible(s->led,false);
        s->id=cab_text(s->button,51,5,82,"",&cab_font16,TEXT);
        s->address=cab_text(s->button,51,27,82,"",&cab_font12,MUTED);
        s->name=cab_text(s->button,136,5,335,"",&cab_font14,TEXT);
        s->location=cab_text(s->button,136,26,335,"",&cab_font12,MUTED);
        s->branch=cab_text(s->button,473,5,91,"",&cab_font14,BLUE);
        s->upstream=cab_text(s->button,473,26,91,"",&cab_font12,MUTED);
        lv_obj_set_style_text_align(s->branch,LV_TEXT_ALIGN_RIGHT,0);
        lv_obj_set_style_text_align(s->upstream,LV_TEXT_ALIGN_RIGHT,0);
    }
    ui.empty=cab_text(ui.panel,LIST_X,109,LIST_W,"",&cab_font16,MUTED);
    lv_obj_set_style_text_align(ui.empty,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_add_event_cb(ui.list,scroll_list,LV_EVENT_SCROLL,NULL);
    lv_obj_add_event_cb(ui.list,scroll_list,LV_EVENT_SCROLL_END,NULL);
}

void cabinet_overview_create(lv_obj_t *parent)
{
    memset(&ui,0,sizeof ui);
    memset(row_order,0,sizeof row_order);
    cab_font12=lv_font_montserrat_12;cab_font12.fallback=&latin12;
    cab_font14=lv_font_montserrat_14;cab_font14.fallback=&latin14;
    cab_font16=lv_font_montserrat_16;cab_font16.fallback=&latin16;
    lv_obj_set_style_pad_all(parent,0,0);
    ui.root=cab_box(parent,0,0,800,437,BG);
    ui.graph=cab_box(ui.root,10,7,780,134,CARD);
    ui.panel=cab_box(ui.root,10,148,780,246,CARD);
    make_toolbar();
    make_rows();
    ui.footer=cab_box(ui.root,0,401,800,36,PANEL);
    ui.range=cab_text(ui.footer,12,11,110,"",&cab_font12,IRIS);
    ui.status=cab_text(ui.footer,123,10,530,"",&cab_font14,TEXT);
    ui.warning=tool(ui.footer,655,0,140,"",action,(void *)WARNINGS);
    lv_obj_set_height(ui.warning,36);
    hmi_split_keyboard_create(&ui.keyboard,ui.root,190);
    lv_obj_set_pos(ui.keyboard.row,0,247);
    lv_obj_t *matrices[]={ui.keyboard.letters,ui.keyboard.numbers};
    for(unsigned i=0;i<2;i++){
        lv_obj_t *m=matrices[i];
        lv_obj_set_style_bg_color(m,lv_color_hex(BG),0);
        lv_obj_set_style_border_width(m,0,0);
        lv_obj_set_style_bg_color(m,lv_color_hex(PANEL),LV_PART_ITEMS);
        lv_obj_set_style_text_color(m,lv_color_hex(TEXT),LV_PART_ITEMS);
        lv_obj_set_style_bg_color(m,lv_color_hex(FOCUS),LV_PART_ITEMS|LV_STATE_PRESSED);
        lv_obj_set_style_radius(m,5,LV_PART_ITEMS);
    }
    lv_obj_add_event_cb(ui.keyboard.letters,keyboard_done,LV_EVENT_VALUE_CHANGED,NULL);
    hmi_split_keyboard_hide(&ui.keyboard);
    hmi_popup_create(&ui.popup,ui.root,&cab_font16,product_ui_note_input);
    ui.popup.field_font=&cab_font16;
    ui.popup.secondary_font=&cab_font14;
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR && !defined(HMI_CABINET_FILE)
    lv_obj_t *next=tool(ui.footer,658,0,136,"Next case",cycle,NULL);
    lv_obj_set_height(next,36);
    bench(0);
#else
    cabinet_overview_render(NULL);
#endif
}

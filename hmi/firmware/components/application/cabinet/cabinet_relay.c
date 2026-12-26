#include "cabinet_relay.h"
#include "cabinet_details.h"
#include "cabinet_identity.h"
#include "cabinet_controller.inc"
#include "product_ui.h"
#include <stdio.h>
#include <stdlib.h>

static struct {
    lv_obj_t *root;
    hmi_popup_t *popup;
    const cab_catalog_t *catalog;
    const cab_display_data_t *data;
    const cab_record_t *record;
    cab_record_t shared;
    cab_scope_t scope;
    void (*filter)(cab_scope_t);
    lv_point_t origin;
    bool group,held,dragged;
    lv_obj_t *output_led,*relay_led,*clock;
    uint16_t number;
    cab_indication_t state;
} view;

void cabinet_power_clear(void)
{
    view.number=0;
    view.output_led=view.relay_led=view.clock=NULL;
}

static lv_obj_t *lamp(int x,int y)
{
    lv_obj_t *o=cab_box(view.root,x-5,y-5,11,11,0x101a22);
    lv_obj_set_style_radius(o,LV_RADIUS_CIRCLE,0);
    lv_obj_set_style_border_width(o,1,0);
    lv_obj_set_style_border_color(o,lv_color_hex(0x9eb7c6),0);
    return o;
}

void cabinet_power_indicate(uint16_t relay,cab_indication_t state)
{
    if(!view.number)return;
    if(relay!=view.number)state=CAB_WAITING;
    if(view.state==state)return;
    view.state=state;
    cab_visible(view.clock,state==CAB_WAITING);
    lv_obj_set_style_bg_color(view.output_led,lv_color_hex(state==CAB_ON?0xff403b:0x101a22),0);
    lv_obj_set_style_bg_color(view.relay_led,lv_color_hex(state==CAB_ON?0x55fa92:0x101a22),0);
}

/* Anchors in the unscaled controller artwork (cabinet_icons.cjs). */
enum { PCB_X=6, PCB_Y=81, PCB_MID=29, PCB_LAMP=103, PCB_END=143 };

static void indicators(int left,int coil,uint16_t number)
{
    if(!number)return;
    view.number=number;
    view.state=CAB_WAITING;
    const int x=left+PCB_X+PCB_LAMP;
    view.output_led=lamp(x,PCB_Y+PCB_MID);
    view.relay_led=lamp(coil,42);
    view.clock=cab_box(view.root,x-7,PCB_Y-10,15,15,0x1e2637);
    lv_obj_set_style_radius(view.clock,LV_RADIUS_CIRCLE,0);
    lv_obj_set_style_border_width(view.clock,1,0);
    lv_obj_set_style_border_color(view.clock,lv_color_hex(MUTED),0);
    cab_box(view.clock,6,2,2,6,MUTED);
    cab_box(view.clock,6,6,5,2,MUTED);
}

static lv_obj_t *centered(lv_obj_t *parent,int x,int y,int width,const char *s,
                          const lv_font_t *font,uint32_t color)
{
    lv_obj_t *label=cab_text(parent,x-width/2,y-lv_font_get_line_height(font)/2,width,s,font,color);
    lv_obj_set_style_text_align(label,LV_TEXT_ALIGN_CENTER,0);
    return label;
}

static lv_obj_t *clear_box(int x,int y,int width,int height)
{
    lv_obj_t *o=cab_box(view.root,x,y,width,height,CARD);
    lv_obj_set_style_bg_opa(o,LV_OPA_TRANSP,0);
    lv_obj_set_style_radius(o,0,0);
    return o;
}

static void interact(lv_event_t *e)
{
    const cab_icon_t kind=(cab_icon_t)(intptr_t)lv_event_get_user_data(e);
    const lv_event_code_t event=lv_event_get_code(e);
    lv_indev_t *dev=lv_indev_active();
    if(event==LV_EVENT_PRESSED){
        view.held=view.dragged=false;
        if(dev)lv_indev_get_point(dev,&view.origin);
        return;
    }
    if(event==LV_EVENT_PRESSING && dev){
        lv_point_t p;
        lv_indev_get_point(dev,&p);
        if(abs(p.x-view.origin.x)>8 || abs(p.y-view.origin.y)>8)view.dragged=true;
    }
    if(view.dragged && dev)return;
    if(event!=LV_EVENT_LONG_PRESSED && event!=LV_EVENT_CLICKED)return;
    if(event==LV_EVENT_CLICKED && view.held){view.held=false;return;}
    product_ui_note_input();
    view.held=event==LV_EVENT_LONG_PRESSED;
    const cab_record_t *r=view.record;
    const char *key=cab_key(r,kind);
    if(!view.held && key){
        view.filter((cab_scope_t){kind,key});
        if(kind!=CI_RELAY)return;
    }
    const cab_asset_live_t *meter=view.data->simulated && r->meter?
        cab_live_find(view.data,r->meter):NULL;
    cabinet_record_details(view.popup,view.catalog,r,kind,meter,view.data->simulated);
}

static void target(int x,int y,int w,int h,cab_icon_t kind)
{
    lv_obj_t *o=clear_box(x,y,w,h);
    lv_obj_add_flag(o,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_opa(o,LV_OPA_20,LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(o,lv_color_hex(IRIS),LV_STATE_PRESSED);
    lv_obj_add_event_cb(o,interact,LV_EVENT_ALL,(void *)(intptr_t)kind);
}

static void picture(cab_icon_t icon,int x,bool known)
{
    lv_obj_t *o=lv_image_create(view.root);
    cabinet_picture(o,icon,x,57,65);
    if(!known){
        lv_obj_set_style_image_recolor(o,lv_color_hex(0x8997a4),0);
        lv_obj_set_style_image_recolor_opa(o,LV_OPA_70,0);
        lv_obj_set_style_image_opa(o,LV_OPA_60,0);
    }
}

static void converter(int x,bool known)
{
    lv_obj_t *body=cab_box(view.root,x-20,31,40,52,0x263645);
    lv_obj_set_style_border_width(body,2,0);
    lv_obj_set_style_border_color(body,lv_color_hex(known?BLUE:MUTED),0);
    for(int i=0;i<3;i++){
        cab_box(body,4+i*10,3,7,5,MUTED);
        cab_box(body,4+i*10,40,7,5,MUTED);
    }
    centered(body,18,24,34,LV_SYMBOL_CHARGE,&cab_font16,known?GOLD:MUTED);
}

static void heading(int x,int width,const char *label,size_t total,bool chosen)
{
    char text[44];
    if(total && chosen)snprintf(text,sizeof text,"%s  1/%u",label,(unsigned)total);
    else if(total)snprintf(text,sizeof text,"%u %s%s",(unsigned)total,label,total==1?"":"s");
    else snprintf(text,sizeof text,"%s",label);
    centered(view.root,x,13,width,text,strlen(text)>10?&cab_font12:&cab_font14,total?IRIS:TEXT);
}

static void supply(int x,int width,cab_stage_t s)
{
    const cab_record_t *r=view.record;
    const bool ps=s.icon==CI_SUPPLY;
    const char *id=ps?r->voltage:s.id;
    const bool known=id && strcmp(id,"?");
    if(ps)converter(x,known);
    else picture(s.icon,x,known);
    const bool phase=s.icon==CI_PHASE,rcd=s.icon==CI_RCD;
    const size_t total=phase || rcd?cab_children(view.catalog,r,s.icon):0;
    if(view.group && !s.id && (rcd || s.icon==CI_BREAKER)){
        const size_t options=cab_children(view.catalog,r,rcd?CI_PHASE:CI_RCD);
        heading(x,width,s.label,options,false);
    }else{
        const bool chosen=phase?r->fid!=NULL:r->breaker!=NULL;
        heading(x,width,s.label,chosen?total:0,chosen);
    }
    const bool active=view.scope.id && s.icon==view.scope.kind;
    if(active)cab_box(view.root,x-width/2+5,95,width-10,30,FOCUS);
    centered(view.root,x,110,width,id?id:"?",id && strlen(id)>7?&cab_font12:&cab_font16,
             !known?MUTED:active?IRIS:phase?GOLD:ps || s.icon==CI_METER?BLUE:TEXT);
    if(!view.group || s.id)target(x-width/2,1,width,132,s.icon);
}

static void controller_board(int left,const cab_record_t *r)
{
    lv_obj_t *pcb=lv_image_create(view.root);
    lv_image_set_src(pcb,&controller);
    const int x=left+PCB_X,y=PCB_Y+PCB_MID;
    lv_obj_set_pos(pcb,x,PCB_Y);
    const char *out=r->address?strchr(r->address,'/'):NULL;
    if(out){
        char slave[16];
        snprintf(slave,sizeof slave,"%.*s",(int)(out-r->address),r->address);
        centered(view.root,x+44,y,34,slave,&cab_font14,0xdafff1);
        centered(view.root,x+78,y,34,out+1,&cab_font14,0xebfff8);
        target(left+2,PCB_Y,PCB_END-2,52,CI_OUTPUT);
    }else{
        lv_obj_set_style_image_opa(pcb,LV_OPA_40,0);
        centered(view.root,x+61,y,80,"?      ?",&cab_font14,MUTED);
    }
}

static void load(int x,size_t count)
{
    const cab_record_t *r=view.record;
    const bool unknown=view.group || r->address_only;
    picture(unknown?CI_UNKNOWN:r->icon,x,!unknown);
    heading(x,70,"Load",0,false);
    const int left=x+33;
    const int width=775-left;
    if(view.group){
        centered(view.root,x,110,45,"?",&cab_font16,MUTED);
        lv_obj_t *n=cab_text(view.root,left,28,width,"",&cab_font16,IRIS);
        lv_label_set_text_fmt(n,"%u output%s",(unsigned)count,count==1?"":"s");
        cab_text(view.root,left,58,width,"Select a row",&cab_font14,TEXT);
        cab_text(view.root,left,81,width,"to see its path",&cab_font12,MUTED);
        return;
    }
    lv_obj_t *name=cab_text(view.root,left,0,width,r->address_only?"Load not documented":r->name,&cab_font14,TEXT);
    lv_label_set_long_mode(name,LV_LABEL_LONG_WRAP);
    lv_obj_set_height(name,LV_SIZE_CONTENT);
    lv_obj_set_style_max_height(name,54,0);
    lv_obj_align(name,LV_ALIGN_LEFT_MID,left,-26);
    cab_text(view.root,left,74,width,r->room?r->room:r->location,&cab_font12,MUTED);
    const char *notice=r->warning?LV_SYMBOL_WARNING " Warning":r->note?"Mapping note":
        r->address_only?"Address only":r->no_protection?"No protection applicable":
        !r->breaker && !r->no_breaker?"Breaker not mapped":"";
    cab_text(view.root,x-23,102,798-x,notice,&cab_font14,r->warning?RED:GOLD);
    target(x-35,1,815-x,132,CI_GENERIC);
}

void cabinet_power_draw(lv_obj_t *root,hmi_popup_t *popup,const cab_catalog_t *catalog,
                        const cab_display_data_t *data,const cab_record_t *record,
                        cab_scope_t scope,void (*filter)(cab_scope_t))
{
    cabinet_power_clear();
    lv_obj_clean(root);
    view.root=root;
    view.popup=popup;
    view.catalog=catalog;
    view.data=data;
    view.filter=filter;
    view.scope=scope;
    view.group=record==NULL;
    size_t outputs=0,relays=0;
    if(!record){
        view.shared=cab_group(catalog,scope);
        record=&view.shared;
        for(size_t i=0;i<catalog->count;i++){
            const cab_record_t *v=catalog->rows+i;
            if(!cab_under(v,scope))continue;
            outputs++;
            if(v->relay)relays++;
        }
    }
    view.record=record;
    const bool relay=record->relay || relays;
    cab_stage_t path[CAB_STAGES];
    const int count=(int)cab_supply(record,path);
    const int pitch=!relay?108:count==5?74:count==4?87:106;
    const int left=count*pitch+1;
    const int coil=left+168;
    const int end=relay?left+254:left+55;
    if(relay){
        lv_obj_t *band=cab_box(root,left,1,208,132,0x1e2637);
        lv_obj_set_style_border_width(band,1,0);
        lv_obj_set_style_border_color(band,lv_color_hex(0x474965),0);
    }
    for(int i=0;i<count;i++){
        int x=i*pitch+pitch/2;
        const int right=i+1<count?x+pitch:relay?coil:end;
        bool dashed=!path[i].id || (i+1<count?!path[i+1].id:view.group);
        cabinet_wire(root,x+(dashed?17:0),57,right-(dashed?16:0),dashed);
    }
    if(relay && !record->address_only)cabinet_wire(root,coil+16,57,end-18,!data->simulated || view.group);
    for(int i=0;i<count;i++)supply(i*pitch+pitch/2,pitch,path[i]);
    if(relay){
        if(!view.group)relays=cab_children(catalog,record,CI_BREAKER);
        heading(coil-12,112,"Relay",relays,!view.group);
        controller_board(left,record);
        picture(CI_RELAY,coil,!view.group);
        if(!view.group && !data->simulated)indicators(left,coil,cab_relay_number(record->relay));
        centered(root,coil+3,110,65,record->relay?record->relay:"?",&cab_font16,view.group?MUTED:IRIS);
        if(!view.group)target(left+PCB_END,1,206-PCB_END,132,CI_RELAY);
    }
    load(end,outputs);
}

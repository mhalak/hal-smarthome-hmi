#include "hmi_popup.h"
#include <stdio.h>
#include <string.h>

enum { CARD=0x151E28, PANEL=0x202B37, BORDER=0x344251, OUTLINE=0x538BA8,
       TEXT=0xEDF3F7, MUTED=0xA9BCCB, ACCENT=0x49BDE9 };

static void visible(lv_obj_t *obj,bool show)
{
    if(show)lv_obj_remove_flag(obj,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(obj,LV_OBJ_FLAG_HIDDEN);
}

static lv_obj_t *box(lv_obj_t *parent,uint32_t color,lv_flex_flow_t flow,int pad,int gap)
{
    lv_obj_t *obj=lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_remove_flag(obj,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(obj,lv_pct(100),LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(obj,lv_color_hex(color),0);
    lv_obj_set_style_bg_opa(obj,LV_OPA_COVER,0);
    lv_obj_set_style_pad_all(obj,pad,0);
    lv_obj_set_style_pad_gap(obj,gap,0);
    lv_obj_set_flex_flow(obj,flow);
    if(flow==LV_FLEX_FLOW_ROW)
        lv_obj_set_flex_align(obj,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    return obj;
}

static lv_obj_t *label(lv_obj_t *parent,const lv_font_t *font)
{
    lv_obj_t *obj=lv_label_create(parent);
    lv_obj_set_style_text_font(obj,font,0);
    lv_label_set_long_mode(obj,LV_LABEL_LONG_DOT);
    lv_label_set_text(obj,"");
    return obj;
}

static void text(lv_obj_t *obj,const char *s,uint32_t color)
{
    if(!s)s="";
    if(strcmp(lv_label_get_text(obj),s))lv_label_set_text(obj,s);
    lv_obj_set_style_text_color(obj,lv_color_hex(color),0);
}

bool hmi_popup_visible(const hmi_popup_t *p)
{
    return p->overlay && !lv_obj_has_flag(p->overlay,LV_OBJ_FLAG_HIDDEN);
}

void hmi_popup_close(hmi_popup_t *p)
{
    if(hmi_popup_visible(p) && p->on_close)p->on_close();
    if(p->overlay)visible(p->overlay,false);
}

static void dismiss(lv_event_t *event)
{
    hmi_popup_t *p=lv_event_get_user_data(event);
    hmi_popup_close(p);
    if(p->on_input)p->on_input();
}

void hmi_popup_create(hmi_popup_t *p,lv_obj_t *parent,const lv_font_t *font,void (*on_input)(void))
{
    *p=(hmi_popup_t){.on_input=on_input};
    /* Block the overview, keeping the parent view navigation available. */
    p->overlay=lv_obj_create(parent);
    lv_obj_remove_style_all(p->overlay);
    lv_obj_add_flag(p->overlay,LV_OBJ_FLAG_FLOATING|LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(p->overlay,LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_size(p->overlay,lv_pct(100),lv_pct(100));
    lv_obj_center(p->overlay);
    lv_obj_set_style_bg_color(p->overlay,lv_color_black(),0);
    lv_obj_set_style_bg_opa(p->overlay,LV_OPA_60,0);
    lv_obj_add_event_cb(p->overlay,dismiss,LV_EVENT_CLICKED,p);

    lv_obj_t *dialog=box(p->overlay,CARD,LV_FLEX_FLOW_COLUMN,12,8);
    lv_obj_set_width(dialog,524);
    lv_obj_center(dialog);
    lv_obj_set_style_radius(dialog,14,0);
    lv_obj_set_style_border_width(dialog,1,0);
    lv_obj_set_style_border_color(dialog,lv_color_hex(OUTLINE),0);

    lv_obj_t *head=box(dialog,CARD,LV_FLEX_FLOW_ROW,0,10);
    lv_obj_set_height(head,44);
    p->title=label(head,font?font:&lv_font_montserrat_16);
    lv_obj_set_width(p->title,0);
    lv_obj_set_flex_grow(p->title,1);
    p->alert=label(head,&lv_font_montserrat_12);
    p->status=label(head,&lv_font_montserrat_14);
    lv_obj_set_style_max_width(p->status,180,0);
    lv_obj_t *close=lv_button_create(head);
    lv_obj_set_size(close,48,44);
    lv_obj_set_style_bg_color(close,lv_color_hex(PANEL),0);
    lv_obj_set_style_pad_all(close,4,0);
    lv_obj_t *icon=label(close,&lv_font_montserrat_16);
    text(icon,LV_SYMBOL_CLOSE,TEXT);
    lv_obj_center(icon);
    lv_obj_add_event_cb(close,dismiss,LV_EVENT_CLICKED,p);

    p->body=box(dialog,PANEL,LV_FLEX_FLOW_COLUMN,14,3);
    lv_obj_set_style_radius(p->body,6,0);
    lv_obj_set_style_max_height(p->body,249,0);
    lv_obj_add_flag(p->body,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(p->body,LV_DIR_VER);

    p->footer=box(dialog,CARD,LV_FLEX_FLOW_ROW,0,12);
    lv_obj_set_height(p->footer,52);
    p->hint=label(p->footer,&lv_font_montserrat_14);
    lv_obj_set_width(p->hint,0);
    lv_obj_set_flex_grow(p->hint,1);
    /* Informational only. No command handler or equipment binding. */
    lv_obj_t *button=lv_button_create(p->footer);
    lv_obj_remove_style_all(button);
    lv_obj_set_size(button,200,48);
    lv_obj_set_style_radius(button,8,0);
    lv_obj_set_style_bg_color(button,lv_color_hex(BORDER),0);
    lv_obj_set_style_bg_opa(button,LV_OPA_COVER,0);
    lv_obj_add_state(button,LV_STATE_DISABLED);
    p->action=label(button,&lv_font_montserrat_16);
    lv_obj_set_width(p->action,184);
    lv_obj_set_style_text_align(p->action,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_center(p->action);
}

static void run_command(lv_event_t *event)
{
    hmi_popup_t *p=lv_event_get_user_data(event);
    if(!hmi_popup_visible(p))return;
    for(unsigned i=0;i<HMI_POPUP_COMMANDS;i++){
        lv_obj_t *button=p->commands[i].button;
        if(lv_event_get_target(event)!=button || !p->commands[i].press ||
           lv_obj_has_state(button,LV_STATE_DISABLED))continue;
        if(p->on_input)p->on_input();
        p->commands[i].press();
        return;
    }
}

static void bind_commands(hmi_popup_t *p,const hmi_popup_config_t *cfg)
{
    const bool paired=cfg->commands[0].caption && cfg->commands[1].caption;
    visible(p->footer,paired || cfg->disabled_action);
    visible(lv_obj_get_parent(p->action),!paired);
    for(unsigned i=0;i<HMI_POPUP_COMMANDS;i++){
        lv_obj_t *b=p->commands[i].button;
        const bool present=paired && cfg->commands[i].caption;
        p->commands[i].press=present?cfg->commands[i].press:NULL;
        if(!present){
            if(b)visible(b,false);
            continue;
        }
        if(!b){
            b=p->commands[i].button=lv_button_create(p->footer);
            lv_obj_remove_style_all(b);
            lv_obj_set_style_radius(b,9,0);
            lv_obj_set_style_bg_opa(b,LV_OPA_COVER,0);
            lv_obj_set_style_bg_opa(b,LV_OPA_40,LV_STATE_DISABLED);
            lv_obj_set_style_bg_opa(b,LV_OPA_70,LV_STATE_PRESSED);
            p->commands[i].caption=label(b,&lv_font_montserrat_16);
            lv_obj_center(p->commands[i].caption);
            lv_obj_add_event_cb(b,run_command,LV_EVENT_CLICKED,p);
        }
        lv_obj_set_size(b,cfg->commands[2].caption?100:136,48);
        visible(b,true);
        lv_obj_set_style_bg_color(b,lv_color_hex(cfg->commands[i].color),0);
        text(p->commands[i].caption,cfg->commands[i].caption,p->commands[i].press?TEXT:MUTED);
        if(p->commands[i].press)lv_obj_remove_state(b,LV_STATE_DISABLED);
        else lv_obj_add_state(b,LV_STATE_DISABLED);
    }
}

static void bind_range(hmi_popup_slot_t *slot,const hmi_popup_row_t *row,uint32_t color)
{
    const double percent=row->percent;
    if(!slot->bar){
        slot->percent=label(slot->line,&lv_font_montserrat_16);
        lv_obj_set_width(slot->percent,92);
        lv_obj_set_style_text_align(slot->percent,LV_TEXT_ALIGN_RIGHT,0);
        slot->bar=lv_bar_create(slot->root);
        lv_obj_set_size(slot->bar,lv_pct(100),5);
        lv_obj_set_style_bg_color(slot->bar,lv_color_hex(BORDER),LV_PART_MAIN);
        lv_obj_set_style_bg_opa(slot->bar,LV_OPA_COVER,LV_PART_MAIN);
        lv_bar_set_range(slot->bar,0,100);
    }
    const int value=hmi_popup_bar_value(percent);
    char used[24]="--";
    if(value>=0)snprintf(used,sizeof used,"%.1f%%",floor(percent*10.0)/10.0);
    text(slot->value,row->value?row->value:used,color);
    if(row->value)text(slot->percent,used,color);
    visible(slot->percent,row->value!=NULL);
    visible(slot->bar,value>=0);
    lv_bar_set_value(slot->bar,value<0?0:value,LV_ANIM_OFF);
    lv_obj_set_style_bg_color(slot->bar,lv_color_hex(color),LV_PART_INDICATOR);
}

static void bind_row(lv_obj_t *body,hmi_popup_slot_t *slot,const hmi_popup_row_t *row,unsigned width)
{
    if(!slot->root){
        slot->root=box(body,PANEL,LV_FLEX_FLOW_COLUMN,0,3);
        lv_obj_set_style_border_side(slot->root,LV_BORDER_SIDE_BOTTOM,0);
        lv_obj_set_style_border_color(slot->root,lv_color_hex(BORDER),0);
        slot->line=box(slot->root,PANEL,LV_FLEX_FLOW_ROW,0,0);
        slot->name=label(slot->line,&lv_font_montserrat_16);
        slot->value=label(slot->line,&lv_font_montserrat_16);
        lv_obj_set_width(slot->value,0);
        lv_obj_set_flex_grow(slot->value,1);
    }
    const bool note=row->kind==HMI_POPUP_NOTE;
    const bool small=note || row->kind==HMI_POPUP_SECONDARY;
    const bool range=row->kind==HMI_POPUP_RANGE;
    const lv_font_t *font=small?&lv_font_montserrat_14:&lv_font_montserrat_16;
    visible(slot->root,true);
    lv_obj_set_style_border_width(slot->root,row->divider?1:0,0);
    lv_obj_set_style_pad_bottom(slot->root,row->divider?3:0,0);
    lv_obj_set_height(slot->line,note?LV_SIZE_CONTENT:small?19:24);
    visible(slot->name,!note);
    lv_obj_set_width(slot->name,width);
    lv_obj_set_style_text_font(slot->name,font,0);
    lv_obj_set_style_text_font(slot->value,font,0);
    lv_label_set_long_mode(slot->value,note?LV_LABEL_LONG_WRAP:LV_LABEL_LONG_DOT);
    text(slot->name,row->name,MUTED);
    uint32_t color=row->color?row->color:note?MUTED:range?ACCENT:TEXT;
    if(range && hmi_popup_bar_value(row->percent)<0)color=MUTED;
    if(range){
        bind_range(slot,row,color);
        return;
    }
    text(slot->value,row->value?row->value:"--",row->value?color:MUTED);
    if(slot->bar){
        visible(slot->percent,false);
        visible(slot->bar,false);
    }
}

void hmi_popup_show(hmi_popup_t *p,const hmi_popup_config_t *config)
{
    const bool opening=!hmi_popup_visible(p);
    text(p->title,config->title,TEXT);
    text(p->status,config->status,config->status_color?config->status_color:MUTED);
    text(p->alert,config->alert,config->alert_color);
    visible(p->alert,config->alert!=NULL);
    text(p->action,config->disabled_action,TEXT);
    text(p->hint,config->footer_hint,MUTED);
    bind_commands(p,config);
    const size_t count=hmi_popup_row_count(config);
    const unsigned width=config->name_width && config->name_width<=220?config->name_width:145;
    for(size_t i=0;i<count;i++)bind_row(p->body,&p->slots[i],&config->rows[i],width);
    for(size_t i=count;i<HMI_POPUP_MAX_ROWS;i++)
        if(p->slots[i].root)visible(p->slots[i].root,false);
    if(opening){
        visible(p->overlay,true);
        lv_obj_move_foreground(p->overlay);
        lv_obj_scroll_to_y(p->body,0,LV_ANIM_OFF);
    }
}

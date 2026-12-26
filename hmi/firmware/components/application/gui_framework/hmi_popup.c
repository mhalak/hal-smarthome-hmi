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

static void cancel_hold(hmi_popup_t *p,unsigned i)
{
    if(p->commands[i].holding && p->hold_hint){
        visible(p->hold_hint,false);
        visible(p->hint,true);
    }
    p->commands[i].holding=false;
    if(p->commands[i].progress)visible(p->commands[i].progress,false);
}

void hmi_popup_cancel_holds(hmi_popup_t *p)
{
    for(unsigned i=0;i<HMI_POPUP_COMMANDS;i++)cancel_hold(p,i);
}

void hmi_popup_close(hmi_popup_t *p)
{
    hmi_popup_cancel_holds(p);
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

/* A hold never completes from a timer, click or release. A lost contact,
 * a delayed sample or a disabled action requires a new press. */
static bool completed(hmi_popup_t *p,unsigned i,lv_event_code_t event)
{
    uint32_t duration=p->commands[i].hold_ms;
    if(!duration)return event==LV_EVENT_CLICKED;
    lv_obj_t *button=p->commands[i].button;
    lv_indev_t *dev=lv_indev_active();
    if(event==LV_EVENT_PRESS_LOST || event==LV_EVENT_RELEASED ||
       !dev || lv_indev_get_type(dev)!=LV_INDEV_TYPE_POINTER || !lv_obj_is_visible(button)){
        cancel_hold(p,i);
        return false;
    }
    lv_point_t at;
    lv_indev_get_point(dev,&at);
    uint32_t now=lv_tick_get();
    if(!lv_obj_hit_test(button,&at) || (event==LV_EVENT_PRESSING && now-p->commands[i].last>=500)){
        cancel_hold(p,i);
        return false;
    }
    if(event==LV_EVENT_PRESSED){
        p->commands[i].holding=true;
        p->commands[i].started=p->commands[i].last=now;
        if(p->on_input)p->on_input();
    }
    if(event!=LV_EVENT_PRESSING || !p->commands[i].holding)return false;
    p->commands[i].last=now;
    const uint32_t elapsed=now-p->commands[i].started;
    if(elapsed>=duration){
        if(p->commands[i].hold_check && elapsed-duration>=p->commands[i].max_wait_ms){
            cancel_hold(p,i);
            return false;
        }
        /* A full bar may wait for a fresh observation only while the same
         * pointer is still pressing. Neither a timer nor a refresh fires it. */
        hmi_hold_result_t result=p->commands[i].hold_check?p->commands[i].hold_check(i):HMI_HOLD_READY;
        if(result!=HMI_HOLD_WAIT){
            cancel_hold(p,i);
            return result==HMI_HOLD_READY;
        }
        if(!p->hold_hint){
            p->hold_hint=label(p->footer,&lv_font_montserrat_14);
            lv_obj_set_width(p->hold_hint,0);
            lv_obj_set_flex_grow(p->hold_hint,1);
            lv_obj_move_to_index(p->hold_hint,1);
            text(p->hold_hint,"Keep holding...",ACCENT);
        }
        visible(p->hint,false);
        visible(p->hold_hint,true);
    }
    lv_obj_t *bar=p->commands[i].progress;
    const uint32_t progress=elapsed<duration?elapsed:duration;
    lv_obj_set_width(bar,(int32_t)((uint64_t)progress*lv_obj_get_width(button)/duration));
    visible(bar,true);
    return false;
}

static void run_command(lv_event_t *event)
{
    const lv_event_code_t code=lv_event_get_code(event);
    if(code!=LV_EVENT_PRESSED && code!=LV_EVENT_PRESSING && code!=LV_EVENT_PRESS_LOST &&
       code!=LV_EVENT_RELEASED && code!=LV_EVENT_CLICKED)return;
    hmi_popup_t *p=lv_event_get_user_data(event);
    if(!hmi_popup_visible(p))return;
    for(unsigned i=0;i<HMI_POPUP_COMMANDS;i++){
        lv_obj_t *button=p->commands[i].button;
        if(lv_event_get_target(event)!=button || !p->commands[i].press ||
           lv_obj_has_state(button,LV_STATE_DISABLED) || !completed(p,i,code))continue;
        if(p->on_input)p->on_input();
        p->commands[i].press();
        return;
    }
}

static void bind_commands(hmi_popup_t *p,const hmi_popup_config_t *cfg)
{
    unsigned count=0;
    for(unsigned i=0;i<HMI_POPUP_COMMANDS;i++)if(cfg->commands[i].caption)count++;
    visible(p->footer,count || cfg->disabled_action);
    visible(lv_obj_get_parent(p->action),!count);
    lv_obj_set_height(p->footer,count==1?64:52);
    for(unsigned i=0;i<HMI_POPUP_COMMANDS;i++){
        lv_obj_t *b=p->commands[i].button;
        const bool present=cfg->commands[i].caption!=NULL;
        if(!present || p->commands[i].press!=cfg->commands[i].press ||
           p->commands[i].hold_check!=cfg->commands[i].hold_check ||
           p->commands[i].max_wait_ms!=cfg->commands[i].max_wait_ms ||
           p->commands[i].hold_ms!=cfg->commands[i].hold_ms)cancel_hold(p,i);
        p->commands[i].press=present?cfg->commands[i].press:NULL;
        p->commands[i].hold_check=present?cfg->commands[i].hold_check:NULL;
        p->commands[i].max_wait_ms=present?cfg->commands[i].max_wait_ms:0;
        p->commands[i].hold_ms=present?cfg->commands[i].hold_ms:0;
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
            p->commands[i].caption=label(b,&lv_font_montserrat_16);
            lv_obj_center(p->commands[i].caption);
            lv_obj_add_event_cb(b,run_command,LV_EVENT_ALL,p);
        }
        if(p->commands[i].hold_ms && !p->commands[i].progress){
            lv_obj_t *bar=p->commands[i].progress=lv_obj_create(b);
            lv_obj_remove_style_all(bar);
            lv_obj_remove_flag(bar,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_size(bar,0,4);
            lv_obj_align(bar,LV_ALIGN_BOTTOM_LEFT,0,-1);
            lv_obj_set_style_bg_color(bar,lv_color_hex(TEXT),0);
            lv_obj_set_style_bg_opa(bar,LV_OPA_COVER,0);
            visible(bar,false);
        }
        lv_obj_set_size(b,count==1?244:count==2?136:100,count==1?60:48);
        lv_obj_set_style_text_font(p->commands[i].caption,
                                   count==1?&lv_font_montserrat_24:&lv_font_montserrat_16,0);
        visible(b,true);
        lv_obj_set_style_bg_color(b,lv_color_hex(cfg->commands[i].color),0);
        lv_obj_set_style_bg_color(b,lv_color_darken(lv_color_hex(cfg->commands[i].color),90),LV_STATE_PRESSED);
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

static void bind_row(hmi_popup_t *popup,hmi_popup_slot_t *slot,const hmi_popup_row_t *row,unsigned width)
{
    if(!slot->root){
        slot->root=box(popup->body,PANEL,LV_FLEX_FLOW_COLUMN,0,3);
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
    const lv_font_t *font=small?popup->secondary_font:popup->field_font;
    if(!font)font=small?&lv_font_montserrat_14:&lv_font_montserrat_16;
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
    if(!opening && (strcmp(lv_label_get_text(p->title),config->title?config->title:"") ||
                    strcmp(lv_label_get_text(p->status),config->status?config->status:"")))
        hmi_popup_cancel_holds(p);
    text(p->title,config->title,TEXT);
    text(p->status,config->status,config->status_color?config->status_color:MUTED);
    text(p->alert,config->alert,config->alert_color);
    visible(p->alert,config->alert!=NULL);
    text(p->action,config->disabled_action,TEXT);
    text(p->hint,config->footer_hint,MUTED);
    bind_commands(p,config);
    const size_t count=hmi_popup_row_count(config);
    const unsigned width=config->name_width && config->name_width<=220?config->name_width:145;
    for(size_t i=0;i<count;i++)bind_row(p,&p->slots[i],&config->rows[i],width);
    for(size_t i=count;i<HMI_POPUP_MAX_ROWS;i++)
        if(p->slots[i].root)visible(p->slots[i].root,false);
    if(opening){
        visible(p->overlay,true);
        lv_obj_move_foreground(p->overlay);
        lv_obj_scroll_to_y(p->body,0,LV_ANIM_OFF);
    }
}

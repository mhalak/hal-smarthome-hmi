#pragma once
#include "lvgl.h"

enum {
    BACKGROUND = 0x10171F,
    HEADER = 0x202B37,
    CARD = 0x151E28,
    BORDER = 0x344251,
    TEXT = 0xEDF3F7,
    MUTED = 0xA9BCCB,
    HOUSE = 0x49BDE9,
};

static inline lv_obj_t *label(lv_obj_t *parent, const char *text, uint32_t color, const lv_font_t *font)
{
    lv_obj_t *item = lv_label_create(parent);
    lv_label_set_text(item, text);
    lv_obj_set_style_text_color(item, lv_color_hex(color), 0);
    lv_obj_set_style_text_font(item, font, 0);
    return item;
}

static inline lv_obj_t *container(lv_obj_t *parent, uint32_t color, lv_flex_flow_t flow)
{
    lv_obj_t *item = lv_obj_create(parent);
    lv_obj_remove_style_all(item);
    lv_obj_remove_flag(item, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(item, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(item, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(item, 12, 0);
    lv_obj_set_style_pad_gap(item, 8, 0);
    lv_obj_set_flex_flow(item, flow);
    return item;
}

static inline lv_obj_t *action_button(lv_obj_t *parent,const char *text,int width,
                               lv_event_cb_t callback,void *context)
{
    lv_obj_t *button=lv_button_create(parent);
    lv_obj_set_size(button,width,48);
    lv_obj_set_style_bg_color(button,lv_color_hex(BORDER),0);
    lv_obj_center(label(button,text,TEXT,&lv_font_montserrat_16));
    lv_obj_add_event_cb(button,callback,LV_EVENT_CLICKED,context);
    return button;
}

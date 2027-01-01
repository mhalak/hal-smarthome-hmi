#pragma once
#include "ui_widgets.h"

/* The name and its explanation stay together when the editor scrolls. */
static inline lv_obj_t *settings_row(lv_obj_t *parent)
{
    lv_obj_t *row=container(parent,CARD,LV_FLEX_FLOW_ROW);
    lv_obj_set_size(row,lv_pct(100),LV_SIZE_CONTENT);
    lv_obj_set_style_pad_ver(row,4,0);
    lv_obj_set_flex_align(row,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    return row;
}

static inline lv_obj_t *settings_caption(lv_obj_t *row,const char *name,const char *hint,bool required)
{
    lv_obj_t *column=container(row,CARD,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_size(column,0,LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(column,0,0);
    lv_obj_set_style_pad_gap(column,2,0);
    lv_obj_set_flex_grow(column,1);
    lv_obj_t *title=label(column,name,TEXT,&lv_font_montserrat_16);
    if(required){
        lv_label_set_recolor(title,true);
        lv_label_set_text_fmt(title,"%s #FF6961 *#",name);
    }
    lv_obj_t *help=label(column,hint,MUTED,&lv_font_montserrat_12);
    lv_obj_set_width(help,lv_pct(100));
    return help;
}

static inline lv_obj_t *settings_dropdown(lv_obj_t *row,const char *options,int32_t width)
{
    lv_obj_t *field=lv_dropdown_create(row);
    lv_dropdown_set_options_static(field,options);
    lv_obj_set_size(field,width,46);
    lv_obj_set_style_text_font(field,&lv_font_montserrat_16,0);
    lv_obj_set_style_bg_color(field,lv_color_hex(HEADER),0);
    lv_obj_set_style_text_color(field,lv_color_hex(TEXT),0);
    lv_obj_set_style_border_color(field,lv_color_hex(BORDER),0);
    lv_obj_t *list=lv_dropdown_get_list(field);
    lv_obj_set_style_text_font(list,&lv_font_montserrat_16,0);
    lv_obj_set_style_bg_color(list,lv_color_hex(HEADER),0);
    lv_obj_set_style_text_color(list,lv_color_hex(TEXT),0);
    lv_obj_set_style_border_color(list,lv_color_hex(BORDER),0);
    lv_obj_set_style_text_line_space(list,20,0);
    return field;
}

static inline void settings_button_hint(lv_obj_t *button,const char *hint)
{
    lv_obj_set_style_pad_ver(button,0,0);
    lv_obj_align(lv_obj_get_child(button,0),LV_ALIGN_CENTER,0,-8);
    lv_obj_align(label(button,hint,0xC4D5E4,&lv_font_montserrat_12),LV_ALIGN_CENTER,0,10);
}

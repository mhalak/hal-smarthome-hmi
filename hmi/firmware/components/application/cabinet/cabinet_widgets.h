#pragma once
#include "cabinet_catalog.h"
#include "cabinet_view_model.h"
#include "hmi_popup.h"

enum { BG=0x10171F,CARD=0x151E28,PANEL=0x202B37,BORDER=0x344251,TEXT=0xEDF3F7,
       MUTED=0xA9BCCB,BLUE=0x6ED2F7,IRIS=0xB5ABFF,GOLD=0xEDC35B,RED=0xFF918B,
       FOCUS=0x33334F };
extern lv_font_t cab_font12,cab_font14,cab_font16;

static inline void cab_visible(lv_obj_t *o,bool show)
{
    if(show)lv_obj_remove_flag(o,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(o,LV_OBJ_FLAG_HIDDEN);
}

static inline lv_obj_t *cab_box(lv_obj_t *parent,int x,int y,int w,int h,uint32_t color)
{
    lv_obj_t *o=lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o,LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(o,x,y);
    lv_obj_set_size(o,w,h);
    lv_obj_set_style_bg_color(o,lv_color_hex(color),0);
    lv_obj_set_style_bg_opa(o,LV_OPA_COVER,0);
    lv_obj_set_style_radius(o,6,0);
    return o;
}

static inline lv_obj_t *cab_text(lv_obj_t *p,int x,int y,int w,const char *s,
                                 const lv_font_t *font,uint32_t color)
{
    lv_obj_t *o=lv_label_create(p);
    lv_obj_set_width(o,w);
    lv_obj_set_height(o,lv_font_get_line_height(font));
    lv_obj_set_pos(o,x,y);
    lv_obj_set_style_text_font(o,font,0);
    lv_obj_set_style_text_color(o,lv_color_hex(color),0);
    lv_label_set_long_mode(o,LV_LABEL_LONG_DOT);
    lv_label_set_text(o,s?s:"");
    return o;
}

static inline void cab_click(lv_obj_t *o,lv_event_cb_t callback,void *arg)
{
    lv_obj_add_flag(o,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(o,lv_color_hex(BORDER),LV_STATE_PRESSED);
    lv_obj_add_event_cb(o,callback,LV_EVENT_CLICKED,arg);
}

static inline cab_icon_t cab_asset_icon(cab_type_t type)
{
    const cab_icon_t icons[]={CI_UNKNOWN,CI_PHASE,CI_RCD,CI_BREAKER,CI_RELAY,CI_METER,CI_SOCKET};
    return cab_type_valid(type)?icons[type]:CI_UNKNOWN;
}

static inline const char *cab_type_label(cab_type_t type)
{
    const char *names[]={"All types","Phase","RCD","Breaker","Relay","Meter","Load"};
    return names[cab_type_valid(type)?type:0];
}

void cabinet_picture(lv_obj_t *picture,cab_icon_t icon,int cx,int cy,int size);
void cabinet_wire(lv_obj_t *parent,int x,int y,int end,bool dashed);
void cabinet_graph_draw(lv_obj_t *graph,const cab_catalog_t *site,const cab_display_data_t *data,
                        size_t selection,hmi_popup_t *popup);
void cabinet_graph_refresh_popup(void);

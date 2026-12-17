/* Exercise the real Water page and LVGL hit testing with synthetic data. */
#include "water_overview.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t frame[800*480*4];
static lv_obj_t *page;

void product_ui_note_input(void) {}

static void flush(lv_display_t *display,const lv_area_t *area,uint8_t *pixels)
{
    (void)area;
    (void)pixels;
    lv_display_flush_ready(display);
}

static lv_obj_t *find_text(lv_obj_t *o,const char *text)
{
    if(lv_obj_has_flag(o,LV_OBJ_FLAG_HIDDEN))return NULL;
    if(lv_obj_check_type(o,&lv_label_class)&&strstr(lv_label_get_text(o),text))return o;
    for(uint32_t i=0;i<lv_obj_get_child_count(o);i++){
        lv_obj_t *match=find_text(lv_obj_get_child(o,i),text);
        if(match)return match;
    }
    return NULL;
}

static void tap(int x,int y)
{
    lv_obj_update_layout(page);
    lv_point_t point={x,y};
    lv_obj_t *target=lv_indev_search_obj(page,&point);
    assert(target);
    lv_obj_send_event(target,LV_EVENT_CLICKED,NULL);
}

static void tap_label(const char *text)
{
    lv_obj_update_layout(page);
    lv_obj_t *label=find_text(page,text);
    assert(label);
    lv_area_t a;
    lv_obj_get_coords(label,&a);
    tap((a.x1+a.x2)/2,(a.y1+a.y2)/2);
}

int main(int argc,char **argv)
{
    assert(argc==2);
    lv_init();
    lv_display_t *display=lv_display_create(800,480);
    lv_display_set_color_format(display,LV_COLOR_FORMAT_XRGB8888);
    lv_display_set_buffers(display,frame,NULL,sizeof frame,LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(display,flush);
    page=lv_screen_active();
    lv_obj_remove_style_all(page);
    lv_obj_set_flex_flow(page,LV_FLEX_FLOW_COLUMN);
    water_overview_create(page);
    for(int node=0;node<8;node++){
        tap(50+100*node,96);
        assert(find_text(page,"Close")&&find_text(page,"Next case"));
        tap_label("Close");
        assert(!find_text(page,"Close"));
    }
    tap_label("F2  ");
    assert(find_text(page,"Sample cartridge"));
    lv_refr_now(display);
    FILE *f=fopen(argv[1],"wb");
    assert(f&&fwrite(frame,1,sizeof frame,f)==sizeof frame);
    fclose(f);
    tap(400,220);
    assert(find_text(page,"Close"));
    tap(50,96); /* backdrop closes without opening the regulator */
    assert(!find_text(page,"Close"));
    tap_label("Filter 1");
    char name[600];
    memset(name,'A',sizeof name-1);
    name[sizeof name-1]=0;
    water_display_data_t data={0};
    data.filters[0].cartridge=name;
    water_overview_render(&data);
    lv_obj_update_layout(page);
    lv_obj_t *body=lv_obj_get_parent(find_text(page,"Cartridge: AAA"));
    assert(lv_obj_get_scroll_bottom(body)>0);
    lv_obj_scroll_to_y(body,80,LV_ANIM_OFF);
    tap_label("Close");
    tap_label("Valve");
    assert(lv_obj_get_scroll_y(body)==0);
    gmr_water_t w={.state=GMR_WATER_LIVE,.position=GMR_VALVE_CLOSED,.leak=GMR_WATER_WET};
    water_overview_snapshot(&w);
    assert(find_text(page,"Physical position: CLOSED"));
    lv_obj_t *card=lv_obj_get_parent(body);
    assert(find_text(card,"LEAKS: WET"));
    w.state=GMR_WATER_STALE;
    water_overview_snapshot(&w);
    assert(find_text(page,"Physical position: UNKNOWN"));
    assert(find_text(card,"LEAKS: UNKNOWN"));
    water_overview_close_details();
    assert(!find_text(page,"Close"));
    return 0;
}

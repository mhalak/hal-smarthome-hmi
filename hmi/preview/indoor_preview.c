/* Render the real shared floor selector with synthetic readings. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "indoor_zone_view.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t frame[800*480*4];
static lv_obj_t *page;
static const indoor_zone_t zones[]={
    {"z1","Study","Ground floor",{HVAC_VALID,21.5}},
    {"z2","Living room","Ground floor",{HVAC_VALID,23}},
    {"z3","Entrance","Ground floor",{HVAC_VALID,18.5}},
    {"z4","Utility room","Ground floor",{HVAC_STALE,30}},
    {"z5","Kitchen","Ground floor",{HVAC_VALID,24}},
    {"z6","Bedroom","Upper floor",{HVAC_MISSING,0}},
    {"z7","Bathroom","Upper floor",{HVAC_UNSUPPORTED,0}}
};

static void render(int step)
{
    indoor_zone_shared_render(zones,sizeof zones/sizeof zones[0],true,step);
}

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


int main(int argc,char **argv)
{
    if(argc!=2)return 2;
    lv_init();
    lv_display_t *display=lv_display_create(800,480);
    lv_display_set_color_format(display,LV_COLOR_FORMAT_XRGB8888);
    lv_display_set_buffers(display,frame,NULL,sizeof frame,LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(display,flush);
    page=lv_screen_active();
    lv_obj_remove_style_all(page);
    lv_obj_set_style_bg_color(page,lv_color_hex(0x10171F),0);
    lv_obj_set_style_bg_opa(page,LV_OPA_COVER,0);
    lv_obj_set_style_pad_all(page,12,0);
    lv_obj_set_style_pad_row(page,8,0);
    lv_obj_set_flex_flow(page,LV_FLEX_FLOW_COLUMN);
    indoor_zone_shared_create(page,NULL,render);
    render(0);
    lv_refr_now(display);
    assert(find_text(page,"Ground floor")&&find_text(page,"Avg 21.8 C"));
    assert(find_text(page,"4/5 zones")&&find_text(page,"stale")&&!find_text(page,"Bedroom"));
    FILE *f=fopen(argv[1],"wb");
    if(!f||fwrite(frame,1,sizeof frame,f)!=sizeof frame)return 1;
    fclose(f);
    tap(754,64);
    render(0);
    assert(find_text(page,"Upper floor")&&find_text(page,"Avg -- C"));
    assert(find_text(page,"0/2 zones")&&!find_text(page,"Kitchen")&&find_text(page,"unsupported"));
    tap(44,64);
    assert(find_text(page,"Ground floor"));
    indoor_zone_shared_render(NULL,0,false,0);
    assert(find_text(page,"No configured zone data")&&!find_text(page,"Ground floor"));
    assert(!find_text(page,"SIMULATION"));
    return 0;
}

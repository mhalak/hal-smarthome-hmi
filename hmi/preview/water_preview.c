/* Exercise the real Water page and LVGL hit testing with synthetic data. */
#include "water_overview.h"
#include "hmi_popup.h"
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

static void capture(lv_display_t *display,const char *path)
{
    lv_refr_now(display);
    FILE *f=fopen(path,"wb");
    assert(f&&fwrite(frame,1,sizeof frame,f)==sizeof frame);
    fclose(f);
}

static void check_action(const char *caption)
{
    lv_obj_t *action=find_text(page,caption);
    assert(action && lv_obj_has_state(lv_obj_get_parent(action),LV_STATE_DISABLED));
}

int main(int argc,char **argv)
{
    assert(argc==2 || argc==4);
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
        assert(find_text(page,LV_SYMBOL_CLOSE)&&find_text(page,"Next case"));
        tap_label(LV_SYMBOL_CLOSE);
        assert(!find_text(page,LV_SYMBOL_CLOSE));
    }
    tap_label("F2");
    assert(find_text(page,"Sample cartridge"));
    check_action("Replace filter");
    capture(display,argv[1]);
    tap(400,220);
    assert(find_text(page,LV_SYMBOL_CLOSE));
    tap(50,96);
    assert(!find_text(page,LV_SYMBOL_CLOSE));

    gmr_water_t w={.state=GMR_WATER_LIVE,.position=GMR_VALVE_CLOSED,.relay=GMR_RELAY_OFF,
        .leak=GMR_WATER_DRY,.valid=GMR_WATER_FLOW|GMR_WATER_TOTAL,.total_m3=120,
        .softener={.valid=GMR_SOFT_SALT|GMR_SOFT_PROGRESS,.salt_pct=62,.regen_pct=35}};
    for(int i=0;i<3;i++){
        w.filters[i]=(gmr_water_filter_t){
            .enabled=GMR_FILTER_VOLUME|GMR_FILTER_AGE,
            .valid=GMR_FILTER_VOLUME|GMR_FILTER_AGE|GMR_FILTER_LITRES|GMR_FILTER_DAYS|
                   GMR_FILTER_CAPACITY|GMR_FILTER_LIFETIME,
            .volume_pct=i==0?105:25,.age_pct=i==1?95:40,.volume_l=i==0?5250:1250,
            .capacity_l=5000,.age_days=i==1?171:72,.lifetime_days=180};
    }
    strcpy(w.filters[0].model,"PP50M20BB");
    strcpy(w.filters[1].model,"PP5M20BB");
    strcpy(w.filters[2].model,"BL20BB");
    water_overview_snapshot(&w);
    lv_obj_update_layout(page);
    if(argc==4)capture(display,argv[2]);
    assert(find_text(page,"50 \xc2\xb5m") && find_text(page,"Carbon"));
    tap_label("PP50M20BB");
    assert(find_text(page,"5250.0 / 5000 L") && find_text(page,"72 / 180 days"));
    check_action("Replace filter");
    if(argc==4)capture(display,argv[3]);
    w.leak=GMR_WATER_WET;
    water_overview_snapshot(&w);
    assert(find_text(page,"LEAK DETECTED"));
    tap_label(LV_SYMBOL_CLOSE);
    tap_label("Valve");
    assert(find_text(page,"CLOSED (feedback)"));
    w.flow_lpm=4;
    water_overview_snapshot(&w);
    assert(find_text(page,"Flow detected with valve closed."));
    tap_label(LV_SYMBOL_CLOSE);
    tap_label("Softener");
    check_action("Add 20 kg salt");
    assert(find_text(page,"62.0%"));
    w.state=GMR_WATER_STALE;
    water_overview_snapshot(&w);
    assert(!find_text(page,"62.0%") && !find_text(page,"PP50M20BB"));
    assert(find_text(page,"Leak unknown"));
    water_overview_close_details();
    assert(!find_text(page,LV_SYMBOL_CLOSE));

    hmi_popup_t sheet;
    hmi_popup_create(&sheet,page,NULL,NULL);
    char note[1200];
    memset(note,'A',sizeof note-1);
    note[sizeof note-1]=0;
    hmi_popup_config_t spec={.title="Test",.rows={{.kind=HMI_POPUP_NOTE,.value=note}}};
    hmi_popup_show(&sheet,&spec);
    lv_obj_update_layout(page);
    assert(lv_obj_get_scroll_bottom(sheet.body)>0);
    lv_obj_scroll_to_y(sheet.body,80,LV_ANIM_OFF);
    hmi_popup_show(&sheet,&spec);
    assert(lv_obj_get_scroll_y(sheet.body)==80);
    hmi_popup_close(&sheet);
    hmi_popup_show(&sheet,&spec);
    assert(lv_obj_get_scroll_y(sheet.body)==0);
    return 0;
}

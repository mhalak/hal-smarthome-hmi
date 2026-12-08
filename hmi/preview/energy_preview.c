/* Host preview: render the Energy Overview with the real view code and the
 * bench scenarios into raw BGRX frames (800 x 448), one file per scenario.
 * Not firmware; see hmi/preview/README.md. */
#include <stdio.h>
#include <stdlib.h>
#include "lvgl.h"
#include "hmi_view_header.h"
#include "sdkconfig.h"
#include "hmi_page_scope.h"
#include "energy_overview.h"
#include "energy_bench_scenarios.h"

enum { W = 800, H = 448 };
static uint8_t frame[W * H * 4];

/* Collaborators of the bench view that are not part of the preview. */
void product_ui_note_input(void) {}
void energy_live_next_case(void) {}

static void flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels)
{
    (void)area;
    (void)pixels;
    lv_display_flush_ready(display);
}

/* The offline view must actually draw all three mandatory nodes, not just
 * a blank card. Sample rendered pixels rather than the input view model. */
static unsigned color_count(int x1,int y1,int x2,int y2,uint32_t rgb)
{
    unsigned count=0;
    for(int y=y1;y<y2;y++)for(int x=x1;x<x2;x++){
        const uint8_t *p=&frame[(y*W+x)*4];
        if(p[0]==(uint8_t)rgb&&p[1]==(uint8_t)(rgb>>8)&&p[2]==(uint8_t)(rgb>>16))count++;
    }
    return count;
}
static bool offline_frame(const char *prefix,lv_display_t *display,lv_obj_t *view,const char *name)
{
    const energy_display_data_t empty={0};
    energy_overview_render(&empty);
    lv_obj_invalidate(view);
    lv_tick_inc(100);
    lv_refr_now(display);
    if(color_count(40,64,124,148,0x1D2835)<1000 ||
       color_count(40,179,124,263,0x1D2835)<1000 ||
       color_count(277,105,387,217,0x202D3A)<1000 ||
       color_count(45,108,120,139,0xA9BCCB)<10 ||
       color_count(45,223,120,254,0xA9BCCB)<10 ||
       color_count(282,174,382,205,0xA9BCCB)<10 ||
       color_count(12,53,429,273,0xEDC35B)>0 ||
       color_count(12,53,429,273,0x65D2A7)>0 ||
       color_count(12,53,429,273,0x49BDE9)>0){
        fprintf(stderr,"Offline flow nodes or muted values missing, or active colors present (%s)\n",name);
        return false;
    }
    char path[256];
    snprintf(path,sizeof path,"%s_%s.bgrx",prefix,name);
    FILE *f=fopen(path,"wb");
    if(!f){perror(path);return false;}
    const bool ok=fwrite(frame,1,sizeof frame,f)==sizeof frame;
    fclose(f);
    return ok;
}

int main(int argc, char **argv)
{
    const char *prefix = argc > 1 ? argv[1] : "energy";
    lv_init();
    lv_display_t *display = lv_display_create(W, H);
    lv_display_set_color_format(display, LV_COLOR_FORMAT_XRGB8888);
    lv_display_set_buffers(display, frame, NULL, sizeof frame, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(display, flush);

    /* Same composition as product_ui.c for the Energy page. */
    lv_obj_t *view = lv_obj_create(NULL);
    lv_obj_remove_style_all(view);
    lv_obj_set_style_bg_color(view, lv_color_hex(0x10171F), 0);
    lv_obj_set_style_bg_opa(view, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(view, LV_FLEX_FLOW_COLUMN);
    const char *const names[VIEW_COUNT] = {
        [ENERGY_PAGE] = "Energy", [CABINET_PAGE] = "Cabinet", [DIAGNOSTICS_PAGE] = "Diagnostics",
    };
    const char *const icons[VIEW_COUNT] = {
        [ENERGY_PAGE] = LV_SYMBOL_CHARGE, [CABINET_PAGE] = LV_SYMBOL_LIST,
        [DIAGNOSTICS_PAGE] = LV_SYMBOL_WARNING,
    };
    const uint32_t colors[VIEW_COUNT] = {
        [ENERGY_PAGE] = 0xEDC35B, [CABINET_PAGE] = 0xA6A0FA, [DIAGNOSTICS_PAGE] = 0xEDAA53,
    };
    const hmi_view_header_actions_t actions = {.page_names = names, .page_icons = icons,
                                               .page_colors = colors};
    lv_obj_t *mode = hmi_view_header_create(view, "ENERGY OVERVIEW", ENERGY_PAGE, VIEW_COUNT, &actions);
    lv_label_set_text(mode, "MANUAL");
    energy_overview_configure_power(false,false,false);
    energy_overview_create(view);
    lv_screen_load(view);
    if(!offline_frame(prefix,display,view,"offline_boot"))return 1;

    energy_overview_configure_power(true,true,true);
    for (unsigned i = 0; i < ENERGY_BENCH_SCENARIO_COUNT; i++) {
        energy_display_data_t d;
        energy_bench_scenario(i, &d);
        energy_overview_render(&d);
        lv_obj_invalidate(view);
        lv_tick_inc(100);
        lv_refr_now(display);
        char path[256];
        snprintf(path, sizeof path, "%s_%u.bgrx", prefix, i);
        FILE *f = fopen(path, "wb");
        if (!f || fwrite(frame, 1, sizeof frame, f) != sizeof frame) {
            perror(path);
            return 1;
        }
        fclose(f);
    }
    if(!offline_frame(prefix,display,view,"offline_recovery"))return 1;
    return 0;
}

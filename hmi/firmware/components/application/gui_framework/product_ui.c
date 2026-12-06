#include "product_ui.h"
#include "hmi_dashboard.h"
#include "energy_overview.h"
#include "water_overview.h"
#include "heating_overview.h"
#include "vrf_overview.h"
#include "cabinet_overview.h"
#include "indoor_zone_view.h"
#include "hmi_navigation.h"
#include "hmi_settings_store.h"
#include "sdkconfig.h"
#include "energy_live.h"
#include "gmr_explorer_view.h"
#include "climate_gmr.h"
#include "gmr_data.h"
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
#include "climate_gmr_bench.h"
#endif

#include "lvgl.h"

enum {
    BACKGROUND = 0x10171F,
    HEADER = 0x202B37,
    CARD = 0x151E28,
    BORDER = 0x344251,
    TEXT = 0xEDF3F7,
    MUTED = 0xA9BCCB,
    SOLAR = 0xEDC35B,
    HOUSE = 0x49BDE9,
    GRID = 0x65D2A7,
};

#if CONFIG_HMI_ENABLE_VRF
enum { VIEW_COUNT=6,CABINET_PAGE=4,DIAGNOSTICS_PAGE=5 };
#else
enum { VIEW_COUNT=5,CABINET_PAGE=3,DIAGNOSTICS_PAGE=4 };
#endif
static lv_obj_t *views[VIEW_COUNT],*mode_labels[VIEW_COUNT];
static hmi_nav_t nav;
static hmi_dashboard_registry_t dashboards;
static bool ready,creation_attempted;
static energy_clock_fn energy_clock;
static hmi_gmr_config_t *climate_config;
static climate_gmr_workspace_t climate_work;
static climate_gmr_snapshot_t climate_snapshot;
static climate_gmr_poll_state_t climate_poll;

static void refresh_climate(lv_timer_t *timer)
{
    (void)timer;
    uint64_t now=0;
    const bool time_ok=energy_clock&&energy_clock(&now);
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
    const climate_gmr_producer_fn producer=climate_gmr_bench_publish;
    const bool simulated=true;
#else
    const climate_gmr_producer_fn producer=NULL;
    const bool simulated=false;
#endif
    if(climate_gmr_poll(&climate_poll,climate_config,gmr_global(),time_ok,now,
                       &climate_work,&climate_snapshot,producer))
        indoor_zone_shared_render(climate_snapshot.zones,climate_snapshot.count,simulated);
}
static hmi_settings_session_t settings;
static hmi_store_status_t store_status;
static lv_obj_t *settings_screen,*settings_title,*settings_status,*setting_values[2];
static const char *const view_names[VIEW_COUNT]={
    "Energy","Water","Heating",
#if CONFIG_HMI_ENABLE_VRF
    "VRF",
#endif
    "Cabinet","Diagnostics"
};
static lv_obj_t *zone_screen;
static bool zones_open;
static const int previous_direction=-1,next_direction=1;

static void apply_navigation(void)
{
    for(unsigned i=0;i<VIEW_COUNT;i++){
        lv_label_set_text(mode_labels[i],nav.mode==HMI_NAV_MANUAL?"MANUAL":"AUTO");
        lv_obj_set_style_text_color(mode_labels[i],
            lv_color_hex(nav.mode==HMI_NAV_MANUAL?HOUSE:MUTED),0);
    }
    if(settings.open || zones_open)hmi_dashboard_hide(&dashboards);
    else (void)hmi_dashboard_show(&dashboards,nav.page);
}

void product_ui_note_input(void)
{
    if(!ready)return;
    hmi_nav_note_input(&nav,lv_tick_get());
    apply_navigation();
}

static void navigation_tick(lv_timer_t *timer)
{
    (void)timer;
    const uint32_t idle=lv_display_get_inactive_time(lv_display_get_default());
    const uint32_t now=lv_tick_get();
    hmi_nav_observe_activity(&nav,now,idle);
    if(hmi_nav_tick(&nav,now)){
        if(nav.mode==HMI_NAV_AUTO){
            if(settings.open)hmi_settings_discard(&settings);
            hmi_dashboard_dismiss_details(&dashboards);
            zones_open=false;
        }
        apply_navigation();
    }
    hmi_dashboard_update(&dashboards,now);
}

static lv_obj_t *label(lv_obj_t *parent, const char *text, uint32_t color, const lv_font_t *font)
{
    lv_obj_t *item = lv_label_create(parent);
    lv_label_set_text(item, text);
    lv_obj_set_style_text_color(item, lv_color_hex(color), 0);
    lv_obj_set_style_text_font(item, font, 0);
    return item;
}

static lv_obj_t *container(lv_obj_t *parent, uint32_t color, lv_flex_flow_t flow)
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

static lv_obj_t *action_button(lv_obj_t *parent,const char *text,int width,
                               lv_event_cb_t callback,void *context)
{
    lv_obj_t *button=lv_button_create(parent);
    lv_obj_set_size(button,width,48);
    lv_obj_set_style_bg_color(button,lv_color_hex(BORDER),0);
    lv_obj_center(label(button,text,TEXT,&lv_font_montserrat_16));
    lv_obj_add_event_cb(button,callback,LV_EVENT_CLICKED,context);
    return button;
}

static void open_zones(lv_event_t *event)
{
    (void)event;
    zones_open=true;
    product_ui_note_input();
    lv_screen_load(zone_screen);
}

static void close_zones(lv_event_t *event)
{
    (void)event;
    zones_open=false;
    product_ui_note_input();
}

static void create_zone_screen(void)
{
    zone_screen=container(NULL,BACKGROUND,LV_FLEX_FLOW_COLUMN);
    lv_obj_t *header=container(zone_screen,HEADER,LV_FLEX_FLOW_ROW);
    lv_obj_set_size(header,lv_pct(100),LV_SIZE_CONTENT);
    action_button(header,"Back",100,close_zones,NULL);
    label(header,"Indoor zones by floor",TEXT,&lv_font_montserrat_24);
    indoor_zone_shared_create(zone_screen,open_zones);
}

static void refresh_draft(void)
{
    lv_label_set_text_fmt(setting_values[0],"%lu s",(unsigned long)settings.draft.auto_seconds);
    lv_label_set_text_fmt(setting_values[1],"%lu s",(unsigned long)settings.draft.manual_seconds);
}

static const char *storage_message(void)
{
    switch(store_status){
        case HMI_STORE_LOADED:return "Stored configuration";
        case HMI_STORE_DEFAULTS:return "Using defaults";
        case HMI_STORE_BAD_RECORD:return "Invalid stored configuration; using defaults";
        default:return "Storage unavailable; changes cannot be saved";
    }
}

static void open_settings(lv_event_t *event)
{
    (void)event;
    hmi_dashboard_dismiss_details(&dashboards);
    hmi_settings_begin(&settings);
    product_ui_note_input();
    lv_label_set_text_fmt(settings_title,"%s settings",view_names[nav.page]);
    lv_label_set_text(settings_status,storage_message());
    refresh_draft();
    lv_screen_load(settings_screen);
}

typedef struct { hmi_setting_field_t field;int32_t delta; } adjustment_t;
static adjustment_t changes[2][4]={
    {{HMI_SETTING_AUTO,-10},{HMI_SETTING_AUTO,-1},{HMI_SETTING_AUTO,1},{HMI_SETTING_AUTO,10}},
    {{HMI_SETTING_MANUAL,-60},{HMI_SETTING_MANUAL,-1},{HMI_SETTING_MANUAL,1},{HMI_SETTING_MANUAL,60}}
};

static void adjust_setting(lv_event_t *event)
{
    adjustment_t *a=lv_event_get_user_data(event);
    product_ui_note_input();
    hmi_settings_adjust(&settings,a->field,a->delta);
    refresh_draft();
    lv_label_set_text(settings_status,"Unsaved changes");
}

static void cancel_settings(lv_event_t *event)
{
    (void)event;
    hmi_settings_discard(&settings);
    product_ui_note_input();
}

static void apply_settings(lv_event_t *event)
{
    (void)event;
    product_ui_note_input();
    hmi_settings_result_t result=hmi_settings_apply(&settings,hmi_settings_save,NULL);
    if(result!=HMI_SETTINGS_APPLIED){
        lv_label_set_text(settings_status,result==HMI_SETTINGS_INVALID?
            "Invalid configuration":"Save failed; previous settings retained");
        return;
    }
    store_status=HMI_STORE_LOADED;
    nav.auto_interval_ms=settings.effective.auto_seconds*1000u;
    nav.manual_timeout_ms=settings.effective.manual_seconds*1000u;
    product_ui_note_input();
}

static void setting_row(lv_obj_t *parent,unsigned index,const char *name,const char *range)
{
    lv_obj_t *row=container(parent,CARD,LV_FLEX_FLOW_ROW);
    lv_obj_set_size(row,lv_pct(100),LV_SIZE_CONTENT);
    lv_obj_set_flex_align(row,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    lv_obj_t *description=container(row,CARD,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_size(description,0,LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(description,1);
    label(description,name,TEXT,&lv_font_montserrat_16);
    label(description,range,MUTED,&lv_font_montserrat_16);
    action_button(row,index?"-60":"-10",58,adjust_setting,&changes[index][0]);
    action_button(row,"-1",48,adjust_setting,&changes[index][1]);
    setting_values[index]=label(row,"",TEXT,&lv_font_montserrat_24);
    lv_obj_set_width(setting_values[index],120);
    lv_obj_set_style_text_align(setting_values[index],LV_TEXT_ALIGN_CENTER,0);
    action_button(row,"+1",48,adjust_setting,&changes[index][2]);
    action_button(row,index?"+60":"+10",58,adjust_setting,&changes[index][3]);
}

static void create_settings(void)
{
    settings_screen=container(NULL,BACKGROUND,LV_FLEX_FLOW_COLUMN);
    lv_obj_t *header=container(settings_screen,HEADER,LV_FLEX_FLOW_ROW);
    lv_obj_set_size(header,lv_pct(100),LV_SIZE_CONTENT);
    settings_title=label(header,"Settings",TEXT,&lv_font_montserrat_24);
    lv_obj_set_flex_grow(settings_title,1);
    label(header,"MANUAL",HOUSE,&lv_font_montserrat_16);

    label(settings_screen,"Global navigation",TEXT,&lv_font_montserrat_24);
    setting_row(settings_screen,0,"AUTO interval","1 - 3600 seconds");
    setting_row(settings_screen,1,"MANUAL timeout","1 - 86400 seconds");
    settings_status=label(settings_screen,"",MUTED,&lv_font_montserrat_16);
    lv_obj_set_width(settings_status,lv_pct(100));
    lv_obj_t *actions=container(settings_screen,HEADER,LV_FLEX_FLOW_ROW);
    lv_obj_set_size(actions,lv_pct(100),LV_SIZE_CONTENT);
    lv_obj_set_flex_align(actions,LV_FLEX_ALIGN_END,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    action_button(actions,"Cancel",120,cancel_settings,NULL);
    action_button(actions,"Apply",120,apply_settings,NULL);
}

static void navigate(lv_event_t *event)
{
    const int *direction=lv_event_get_user_data(event);
    hmi_dashboard_dismiss_details(&dashboards);
    hmi_nav_move(&nav,*direction,lv_tick_get());
    apply_navigation();
}

static void nav_button(lv_obj_t *header, const char *text, const int *direction)
{
    lv_obj_t *button = lv_button_create(header);
    lv_obj_set_size(button, 52, 48);
    lv_obj_set_style_bg_color(button, lv_color_hex(BORDER), 0);
    lv_obj_center(label(button, text, TEXT, &lv_font_montserrat_24));
    lv_obj_add_event_cb(button, navigate, LV_EVENT_CLICKED, (void *)direction);
}

static void view_header(lv_obj_t *view, const char *title, unsigned page)
{
    lv_obj_t *header = container(view, HEADER, LV_FLEX_FLOW_ROW);
    lv_obj_set_size(header, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    nav_button(header, LV_SYMBOL_LEFT, &previous_direction);
    lv_obj_t *heading = label(header, title, TEXT, &lv_font_montserrat_24);
    lv_obj_set_flex_grow(heading, 1);
    mode_labels[page]=label(header,"AUTO",MUTED,&lv_font_montserrat_16);
    lv_obj_t *count=label(header,"",MUTED,&lv_font_montserrat_16);
    lv_label_set_text_fmt(count,"%u/%u",page+1,(unsigned)VIEW_COUNT);
    action_button(header,LV_SYMBOL_SETTINGS,52,open_settings,NULL);
    nav_button(header, LV_SYMBOL_RIGHT, &next_direction);
}

static void energy_view(lv_obj_t *view)
{
    view_header(view, "Energy", 0);
    energy_overview_create(view);
    energy_live_start(energy_clock);
}

static void water_view(lv_obj_t *view)
{
    view_header(view, "Water", 1);
    water_overview_create(view);
}

static void heating_view(lv_obj_t *view)
{
    view_header(view, "Heating", 2);
    heating_overview_create(view);
}

#if CONFIG_HMI_ENABLE_VRF
static void vrf_view(lv_obj_t *view)
{
    view_header(view, "VRF", 3);
    vrf_overview_create(view);
}
#endif

static void cabinet_view(lv_obj_t *view)
{
    view_header(view, "Electrical Cabinet", CABINET_PAGE);
    cabinet_overview_create(view);
}

static void touch_view(lv_obj_t *view)
{
    view_header(view, "Diagnostics / GMR", DIAGNOSTICS_PAGE);
    gmr_explorer_view_create(view,energy_clock);
}

typedef struct {
    unsigned page;
    const char *id;
    void (*build)(lv_obj_t *);
    void (*dismiss)(void);
} dashboard_context_t;

static dashboard_context_t dashboard_contexts[VIEW_COUNT]={
    {0,"energy",energy_view,NULL},
    {1,"water",water_view,water_overview_close_details},
    {2,"heating",heating_view,NULL},
#if CONFIG_HMI_ENABLE_VRF
    {3,"vrf",vrf_view,vrf_overview_close_details},
#endif
    {CABINET_PAGE,"cabinet",cabinet_view,cabinet_overview_close_details},
    {DIAGNOSTICS_PAGE,"diagnostics",touch_view,gmr_explorer_view_close_details},
};
static bool dashboard_create(void *context)
{
    const dashboard_context_t *d=context;
    views[d->page]=container(NULL,BACKGROUND,LV_FLEX_FLOW_COLUMN);
    if(!views[d->page])return false;
    d->build(views[d->page]);
    return true;
}
static void dashboard_activate(void *context)
{
    const dashboard_context_t *d=context;
    if(lv_screen_active()!=views[d->page])lv_screen_load(views[d->page]);
}
static void dashboard_update(void *context,uint32_t tick)
{
    const dashboard_context_t *d=context;
    if(d->page==DIAGNOSTICS_PAGE)gmr_explorer_view_update(tick);
}
static void dashboard_deactivate(void *context)
{
    const dashboard_context_t *d=context;
    if(d->page==DIAGNOSTICS_PAGE)gmr_explorer_view_close_details();
}
static void dashboard_dismiss(void *context)
{
    const dashboard_context_t *d=context;
    if(d->dismiss)d->dismiss();
}
bool product_ui_prepare_bench(void)
{
    return energy_live_prepare_bench();
}
bool product_ui_create(bool (*monotonic_ms)(uint64_t *),struct hmi_gmr_config *config)
{
    if(creation_attempted)return ready;
    creation_attempted=true;
    energy_clock=monotonic_ms;
    climate_config=config;
    hmi_dashboard_init(&dashboards);
    for(unsigned i=0;i<VIEW_COUNT;i++){
        dashboard_context_t *context=&dashboard_contexts[i];
        const hmi_dashboard_t d={context->id,context,dashboard_create,dashboard_activate,
                                dashboard_deactivate,dashboard_update,dashboard_dismiss};
        if(!hmi_dashboard_register(&dashboards,&d))return false;
    }
    create_zone_screen();
    if(!hmi_dashboard_start(&dashboards))return false;
    settings.effective=(hmi_settings_t){CONFIG_HMI_AUTO_INTERVAL_S,CONFIG_HMI_MANUAL_TIMEOUT_S};
    store_status=hmi_settings_load(&settings.effective);
    create_settings();
    if(!hmi_nav_init(&nav,(unsigned)hmi_dashboard_count(&dashboards),
                     settings.effective.auto_seconds*1000u,
                     settings.effective.manual_seconds*1000u,lv_tick_get())){
        if(!hmi_nav_init(&nav,VIEW_COUNT,30000,600000,lv_tick_get()))return false;
    }
    if(!lv_timer_create(navigation_tick,100,NULL))return false;
    if(!lv_timer_create(refresh_climate,1000,NULL))return false;
    refresh_climate(NULL);
    ready=true;
    apply_navigation();
    return true;
}

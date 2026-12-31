#include "product_ui.h"
#include "hmi_dashboard.h"
#include "hmi_view_header.h"
#include "diagnostics_manager.h"
#include "ui_widgets.h"
#include "settings_view.h"
#include "energy_overview.h"
#include "water_overview.h"
#include "heating_overview.h"
#include "vrf_overview.h"
#include "cabinet_overview.h"
#include "indoor_zone_view.h"
#include "hmi_navigation.h"
#include "sdkconfig.h"
#include "hmi_page_scope.h"
#if CONFIG_HMI_DIAG_LOG_INTERVAL_S > 0
#include "hmi_timeline.h"
#endif
#if CONFIG_HMI_ENABLE_WATER && (CONFIG_HMI_LIVE_TELEMETRY_ONLY || CONFIG_HMI_MAIN_VALVE_CONTROL) && !CONFIG_HMI_DEVELOPMENT_SIMULATOR
#include "gmr_water.h"
static void refresh_water(bool force);
#endif
#include "energy_live.h"
#include "gmr_explorer_view.h"
#include "climate_gmr.h"
#include "gmr_data.h"
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
#include "climate_gmr_bench.h"
#endif

#include "lvgl.h"
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#else
#define EXT_RAM_BSS_ATTR
#endif

static lv_obj_t *views[VIEW_COUNT],*mode_labels[VIEW_COUNT];
static hmi_view_header_connectivity_t connectivity[VIEW_COUNT];
static hmi_nav_t nav;
static hmi_dashboard_registry_t dashboards;
static bool ready,creation_attempted;
static energy_clock_fn energy_clock;
static hmi_gmr_config_t *climate_config;
/* GUI timer scratch and snapshot have stable lifetimes and no DMA or ISR
 * users. Keep internal RAM for Wi-Fi on profiles with external BSS. */
static EXT_RAM_BSS_ATTR climate_gmr_workspace_t climate_work;
static EXT_RAM_BSS_ATTR climate_gmr_snapshot_t climate_snapshot;
static climate_gmr_poll_state_t climate_poll;

#if CONFIG_HMI_ENABLE_HEATING || CONFIG_HMI_ENABLE_VRF
static void render_zones(int step)
{
    if(step)product_ui_note_input();
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
    const bool simulated=true;
#else
    const bool simulated=false;
#endif
    indoor_zone_shared_render(climate_snapshot.zones,climate_snapshot.count,simulated,step);
}
#endif

static void refresh_climate(lv_timer_t *timer)
{
    (void)timer;
    uint64_t now=0;
    const bool time_ok=energy_clock&&energy_clock(&now);
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
    const climate_gmr_producer_fn producer=climate_gmr_bench_publish;
#else
    const climate_gmr_producer_fn producer=NULL;
#endif
    /* Keep climate GMR/bench data available to Diagnostics even when
       no climate GUI is enabled. Only render an existing zone view. */
    const bool changed=climate_gmr_poll(&climate_poll,climate_config,gmr_global(),time_ok,now,
                                       &climate_work,&climate_snapshot,producer);
#if CONFIG_HMI_ENABLE_HEATING || CONFIG_HMI_ENABLE_VRF
    if(changed)render_zones(0);
#else
    (void)changed;
#endif
}
static const char *const view_names[VIEW_COUNT]={
    [ENERGY_PAGE]="Energy",
#if CONFIG_HMI_ENABLE_WATER
    [WATER_PAGE]="Water",
#endif
#if CONFIG_HMI_ENABLE_HEATING
    [HEATING_PAGE]="Heating",
#endif
#if CONFIG_HMI_ENABLE_VRF
    [VRF_PAGE]="VRF",
#endif
    [CABINET_PAGE]="Cabinet",[DIAGNOSTICS_PAGE]="Diagnostics"
};
#if CONFIG_HMI_ENABLE_HEATING || CONFIG_HMI_ENABLE_VRF
static lv_obj_t *zone_screen;
#endif
static bool zones_open;
static const int previous_direction=-1,next_direction=1;

static void apply_navigation(void)
{
#if CONFIG_HMI_DIAG_LOG_INTERVAL_S > 0
    hmi_timeline_page(settings_view_is_open()?"Settings":zones_open?"Zones":view_names[nav.page]);
#endif
    for(unsigned i=0;i<VIEW_COUNT;i++){
        lv_label_set_text(mode_labels[i],nav.mode==HMI_NAV_MANUAL?"MANUAL":"AUTO");
    }
    if(settings_view_is_open() || zones_open)hmi_dashboard_hide(&dashboards);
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
            settings_view_dismiss();
            hmi_dashboard_dismiss_details(&dashboards);
            zones_open=false;
        }
        apply_navigation();
    }
    hmi_dashboard_update(&dashboards,now);
    static uint32_t last_connectivity_poll;
    if (now - last_connectivity_poll >= 500u) {
        last_connectivity_poll = now;
        static hmi_wifi_level_t level = HMI_WIFI_HIDDEN;
        hmi_diag_connectivity_t link = {0};
        (void)diagnostics_connectivity(diagnostics_global(), &link);
        level = hmi_wifi_level(level, link.enabled, link.wifi, link.rssi);
        for (unsigned i = 0; i < VIEW_COUNT; ++i) {
            hmi_view_header_set_connectivity(&connectivity[i], level, link.mqtt);
            hmi_view_header_set_clock(&connectivity[i], link.utc_ms);
        }
    }
}

#if CONFIG_HMI_ENABLE_HEATING || CONFIG_HMI_ENABLE_VRF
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
    indoor_zone_shared_create(zone_screen,open_zones,render_zones);
}
#endif

static void open_settings(lv_event_t *event)
{
    (void)event;
    hmi_dashboard_dismiss_details(&dashboards);
    settings_view_open(view_names[nav.page],nav.page==ENERGY_PAGE);
}

static void configure_energy(hmi_settings_t value)
{
    energy_overview_configure_battery(value.battery_node);
    energy_overview_configure_solar(value.solar_node);
    energy_overview_configure_grid_limit(value.grid_limit_dkw*100u);
    energy_overview_configure_phase_fuse(value.phase_fuse_a);
}

static void settings_committed(hmi_settings_t value)
{
    nav.auto_interval_ms=value.auto_seconds*1000u;
    nav.manual_timeout_ms=value.manual_seconds*1000u;
    configure_energy(value);
}

static void navigate(lv_event_t *event)
{
    const int *direction=lv_event_get_user_data(event);
    hmi_dashboard_dismiss_details(&dashboards);
    hmi_nav_move(&nav,*direction,lv_tick_get());
    apply_navigation();
}

static void select_view(lv_event_t *event)
{
    const unsigned page = (unsigned)(uintptr_t)lv_event_get_user_data(event);
    hmi_dashboard_dismiss_details(&dashboards);
    hmi_nav_select(&nav, page, lv_tick_get());
    apply_navigation();
}

static const hmi_page_badge_t view_icons[VIEW_COUNT] = {
    [ENERGY_PAGE] = HMI_BADGE_ENERGY,
#if CONFIG_HMI_ENABLE_WATER
    [WATER_PAGE] = HMI_BADGE_WATER,
#endif
#if CONFIG_HMI_ENABLE_HEATING
    [HEATING_PAGE] = HMI_BADGE_HEATING,
#endif
#if CONFIG_HMI_ENABLE_VRF
    [VRF_PAGE] = HMI_BADGE_VRF,
#endif
    [CABINET_PAGE] = HMI_BADGE_CABINET,
    [DIAGNOSTICS_PAGE] = HMI_BADGE_DIAGNOSTICS,
};

/* Page accents, matching the V3 palette (Energy uses the solar colour). */
static const uint32_t view_colors[VIEW_COUNT] = {
    [ENERGY_PAGE] = 0xEDC35B,
#if CONFIG_HMI_ENABLE_WATER
    [WATER_PAGE] = 0x49BDE9,
#endif
#if CONFIG_HMI_ENABLE_HEATING
    [HEATING_PAGE] = 0xE07A8F,
#endif
#if CONFIG_HMI_ENABLE_VRF
    [VRF_PAGE] = 0x59AAA5,
#endif
    [CABINET_PAGE] = 0xA6A0FA,
    [DIAGNOSTICS_PAGE] = 0xEDAA53,
};

static void view_header(lv_obj_t *view, const char *title, unsigned page)
{
    const hmi_view_header_actions_t actions = {
         .navigate = navigate, .previous = (void *)&previous_direction,
        .next = (void *)&next_direction, .settings = open_settings,
        .select = select_view, .page_names = view_names, .page_icons = view_icons,
        .page_colors = view_colors,
        .connectivity = &connectivity[page]
    };
    mode_labels[page] = hmi_view_header_create(view, title, page, VIEW_COUNT, &actions);
}

/* Content area under the header for views that keep the padded layout. */
static lv_obj_t *view_content(lv_obj_t *view)
{
    lv_obj_t *content = container(view, BACKGROUND, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_width(content, lv_pct(100));
    lv_obj_set_flex_grow(content, 1);
    return content;
}

static void energy_view(lv_obj_t *view)
{
    view_header(view, "ENERGY OVERVIEW", ENERGY_PAGE);
    energy_overview_create(view);
    energy_live_start(energy_clock);
}

#if CONFIG_HMI_ENABLE_WATER
static void water_view(lv_obj_t *view)
{
    view_header(view, "WATER", WATER_PAGE);
    water_overview_create(view_content(view));
}
#endif

#if CONFIG_HMI_ENABLE_HEATING
static void heating_view(lv_obj_t *view)
{
    view_header(view, "HEATING", HEATING_PAGE);
    heating_overview_create(view_content(view));
}
#endif

#if CONFIG_HMI_ENABLE_VRF
static void vrf_view(lv_obj_t *view)
{
    view_header(view, "VRF", VRF_PAGE);
    vrf_overview_create(view_content(view));
}
#endif

static void cabinet_view(lv_obj_t *view)
{
    view_header(view, "ELECTRICAL CABINET", CABINET_PAGE);
    cabinet_overview_create(view_content(view));
}

static void touch_view(lv_obj_t *view)
{
    view_header(view, "DIAGNOSTICS / GMR", DIAGNOSTICS_PAGE);
    gmr_explorer_view_create(view_content(view),energy_clock);
}

typedef struct {
    unsigned page;
    const char *id;
    void (*build)(lv_obj_t *);
    void (*dismiss)(void);
} dashboard_context_t;

static dashboard_context_t dashboard_contexts[VIEW_COUNT]={
    [ENERGY_PAGE]={ENERGY_PAGE,"energy",energy_view,NULL},
#if CONFIG_HMI_ENABLE_WATER
    [WATER_PAGE]={WATER_PAGE,"water",water_view,water_overview_close_details},
#endif
#if CONFIG_HMI_ENABLE_HEATING
    [HEATING_PAGE]={HEATING_PAGE,"heating",heating_view,NULL},
#endif
#if CONFIG_HMI_ENABLE_VRF
    [VRF_PAGE]={VRF_PAGE,"vrf",vrf_view,vrf_overview_close_details},
#endif
    [CABINET_PAGE]={CABINET_PAGE,"cabinet",cabinet_view,cabinet_overview_close_details},
    [DIAGNOSTICS_PAGE]={DIAGNOSTICS_PAGE,"diagnostics",touch_view,gmr_explorer_view_close_details},
};
static bool dashboard_create(void *context)
{
    const dashboard_context_t *d=context;
    views[d->page]=container(NULL,BACKGROUND,LV_FLEX_FLOW_COLUMN);
    if(!views[d->page])return false;
    lv_obj_set_style_pad_all(views[d->page],0,0);
    lv_obj_set_style_pad_gap(views[d->page],0,0);
    lv_obj_t *canvas = container(views[d->page], BACKGROUND, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_size(canvas, lv_pct(100), lv_pct(100));
    lv_obj_set_style_pad_all(canvas, 0, 0);
    lv_obj_set_style_pad_gap(canvas, 0, 0);
    d->build(canvas);
    return true;
}
#if CONFIG_HMI_ENABLE_WATER && (CONFIG_HMI_LIVE_TELEMETRY_ONLY || CONFIG_HMI_MAIN_VALVE_CONTROL) && !CONFIG_HMI_DEVELOPMENT_SIMULATOR
static void refresh_water(bool force)
{
    static uint32_t revision;
    static gmr_water_state_t state;
    uint64_t now;
    gmr_water_t water={0};
    unsigned warning=0;
    if(energy_clock && energy_clock(&now)){
        water=gmr_water_display_read(now);
        if(water.state==GMR_WATER_STALE)warning=61;
        else if(water.state==GMR_WATER_HELD && now>=water.received_ms &&
                now-water.received_ms>=GMR_WATER_FRESH_MS)
            warning=(unsigned)((now-water.received_ms)/1000);
    }
    hmi_view_header_set_age(&connectivity[WATER_PAGE],warning);
    if(force||revision!=water.revision||state!=water.state){
        water_overview_snapshot(&water);
        revision=water.revision;
        state=water.state;
    }
}
#endif
static void sync_cabinet(bool active)
{
    uint64_t now;
    if(energy_clock && energy_clock(&now))cabinet_overview_sync(active,now);
}
static void dashboard_activate(void *context)
{
    const dashboard_context_t *d=context;
    if(lv_screen_active()!=views[d->page])lv_screen_load(views[d->page]);
    if(d->page==ENERGY_PAGE)energy_live_select(true);
    if(d->page==CABINET_PAGE)sync_cabinet(true);
#if CONFIG_HMI_ENABLE_WATER && (CONFIG_HMI_LIVE_TELEMETRY_ONLY || CONFIG_HMI_MAIN_VALVE_CONTROL) && !CONFIG_HMI_DEVELOPMENT_SIMULATOR
    if(d->page==WATER_PAGE)refresh_water(true);
#endif
}
static void dashboard_update(void *context,uint32_t tick)
{
    const dashboard_context_t *d=context;
    if(d->page==ENERGY_PAGE)hmi_view_header_set_age(&connectivity[ENERGY_PAGE],energy_live_warning());
    if(d->page==CABINET_PAGE)sync_cabinet(true);
    if(d->page==DIAGNOSTICS_PAGE)gmr_explorer_view_update(tick);
#if CONFIG_HMI_ENABLE_WATER && (CONFIG_HMI_LIVE_TELEMETRY_ONLY || CONFIG_HMI_MAIN_VALVE_CONTROL) && !CONFIG_HMI_DEVELOPMENT_SIMULATOR
    if(d->page==WATER_PAGE){
        refresh_water(false);
#if CONFIG_HMI_MAIN_VALVE_CONTROL
        static uint32_t last_poll;
        if(tick-last_poll>=250){
            last_poll=tick;
            water_overview_poll_valve();
        }
#endif
    }
#endif
}
static void dashboard_deactivate(void *context)
{
    const dashboard_context_t *d=context;
    if(d->page==ENERGY_PAGE)energy_live_select(false);
    if(d->page==CABINET_PAGE)sync_cabinet(false);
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
void product_ui_configure_energy(bool pv,bool grid,bool house)
{
    energy_overview_configure_power(pv,grid,house);
}

void product_ui_bind_energy_history(const product_energy_history_port_t *port)
{
    energy_live_bind_history(port);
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
#if CONFIG_HMI_ENABLE_HEATING || CONFIG_HMI_ENABLE_VRF
    create_zone_screen();
#endif
    if(!hmi_dashboard_start(&dashboards))return false;
    const hmi_settings_t initial=settings_view_create(settings_committed);
    configure_energy(initial);
    if(!hmi_nav_init(&nav,(unsigned)hmi_dashboard_count(&dashboards),
                     initial.auto_seconds*1000u,
                     initial.manual_seconds*1000u,lv_tick_get())){
        if(!hmi_nav_init(&nav,VIEW_COUNT,30000,600000,lv_tick_get()))return false;
    }
    hmi_nav_set_auto_page(&nav, ENERGY_PAGE);
    if(!lv_timer_create(navigation_tick,100,NULL))return false;
    if(!lv_timer_create(refresh_climate,1000,NULL))return false;
    refresh_climate(NULL);
    ready=true;
    apply_navigation();
    return true;
}

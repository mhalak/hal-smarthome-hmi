#include "product_ui.h"
#include "hmi_dashboard.h"
#include "hmi_view_header.h"
#include "diagnostics_manager.h"
#include "hmi_split_keyboard.h"
#include "energy_overview.h"
#include "water_overview.h"
#include "heating_overview.h"
#include "vrf_overview.h"
#include "cabinet_overview.h"
#include "indoor_zone_view.h"
#include "hmi_navigation.h"
#include "hmi_settings_store.h"
#include "sdkconfig.h"
#if CONFIG_HMI_LIVE_TELEMETRY_ONLY
#include "hmi_live_editor.h"
#endif
#include "hmi_page_scope.h"
#include "energy_live.h"
#include "gmr_explorer_view.h"
#include "climate_gmr.h"
#include "gmr_data.h"
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
#include "climate_gmr_bench.h"
#endif

#include "lvgl.h"
#include <string.h>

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

static lv_obj_t *views[VIEW_COUNT],*mode_labels[VIEW_COUNT];
static hmi_view_header_connectivity_t connectivity[VIEW_COUNT];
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
#else
    const climate_gmr_producer_fn producer=NULL;
#endif
    /* Keep climate GMR/bench data available to Diagnostics even when
       no climate GUI is enabled. Only render an existing zone view. */
    const bool changed=climate_gmr_poll(&climate_poll,climate_config,gmr_global(),time_ok,now,
                                       &climate_work,&climate_snapshot,producer);
#if CONFIG_HMI_ENABLE_HEATING || CONFIG_HMI_ENABLE_VRF
#if CONFIG_HMI_DEVELOPMENT_SIMULATOR
    const bool simulated=true;
#else
    const bool simulated=false;
#endif
    if(changed)
        indoor_zone_shared_render(climate_snapshot.zones,climate_snapshot.count,simulated);
#else
    (void)changed;
#endif
}
static hmi_settings_session_t settings;
static hmi_store_status_t store_status;
static lv_obj_t *settings_screen,*settings_title,*settings_status,*setting_values[4];
static lv_obj_t *energy_settings,*battery_value,*solar_value;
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
#if CONFIG_HMI_LIVE_TELEMETRY_ONLY
static bool communication_open;
static void discard_communication(void);
#endif
static const int previous_direction=-1,next_direction=1;

static void apply_navigation(void)
{
    for(unsigned i=0;i<VIEW_COUNT;i++){
        lv_label_set_text(mode_labels[i],nav.mode==HMI_NAV_MANUAL?"MANUAL":"AUTO");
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
#if CONFIG_HMI_LIVE_TELEMETRY_ONLY
            if(communication_open)discard_communication();
#endif
            if(settings.open)hmi_settings_discard(&settings);
            hmi_dashboard_dismiss_details(&dashboards);
            zones_open=false;
        }
        apply_navigation();
    }
    hmi_dashboard_update(&dashboards,now);
    static uint32_t last_connectivity_poll;
    if (now - last_connectivity_poll >= 500u) {
        last_connectivity_poll = now;
        bool wifi = false, mqtt = false;
        (void)diagnostics_connectivity(diagnostics_global(), &wifi, &mqtt);
        for (unsigned i = 0; i < VIEW_COUNT; ++i)
            hmi_view_header_set_connectivity(&connectivity[i], wifi, mqtt);
    }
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
    indoor_zone_shared_create(zone_screen,open_zones);
}
#endif

static void refresh_draft(void)
{
    lv_label_set_text_fmt(setting_values[0],"%lu s",(unsigned long)settings.draft.auto_seconds);
    lv_label_set_text_fmt(setting_values[1],"%lu s",(unsigned long)settings.draft.manual_seconds);
    lv_label_set_text_fmt(setting_values[2],"%lu.%lu kW",(unsigned long)(settings.draft.grid_limit_dkw/10u),
                          (unsigned long)(settings.draft.grid_limit_dkw%10u));
    lv_label_set_text_fmt(setting_values[3],"%lu A",(unsigned long)settings.draft.phase_fuse_a);
    lv_label_set_text(battery_value,settings.draft.battery_node?"Shown":"Hidden");
    lv_label_set_text(solar_value,settings.draft.solar_node?"Shown":"Hidden");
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
    /* Contextual: the Energy section only appears in Energy settings. */
    if(nav.page==ENERGY_PAGE)lv_obj_remove_flag(energy_settings,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(energy_settings,LV_OBJ_FLAG_HIDDEN);
    refresh_draft();
    lv_obj_scroll_to_y(settings_screen,0,LV_ANIM_OFF);
    lv_screen_load(settings_screen);
}

typedef struct { hmi_setting_field_t field;int32_t delta; } adjustment_t;
static adjustment_t changes[4][4]={
    {{HMI_SETTING_AUTO,-10},{HMI_SETTING_AUTO,-1},{HMI_SETTING_AUTO,1},{HMI_SETTING_AUTO,10}},
    {{HMI_SETTING_MANUAL,-60},{HMI_SETTING_MANUAL,-1},{HMI_SETTING_MANUAL,1},{HMI_SETTING_MANUAL,60}},
    /* Grid connection limit in 0.1 kW steps. */
    {{HMI_SETTING_GRID_LIMIT,-10},{HMI_SETTING_GRID_LIMIT,-1},{HMI_SETTING_GRID_LIMIT,1},
     {HMI_SETTING_GRID_LIMIT,10}},
    /* Phase fuse in 1 A steps. */
    {{HMI_SETTING_PHASE_FUSE,-10},{HMI_SETTING_PHASE_FUSE,-1},{HMI_SETTING_PHASE_FUSE,1},
     {HMI_SETTING_PHASE_FUSE,10}}
};
static const char *const change_labels[4][4]={
    {"-10","-1","+1","+10"},{"-60","-1","+1","+60"},{"-1.0","-0.1","+0.1","+1.0"},
    {"-10","-1","+1","+10"}
};

static void adjust_setting(lv_event_t *event)
{
    adjustment_t *a=lv_event_get_user_data(event);
    product_ui_note_input();
    hmi_settings_adjust(&settings,a->field,a->delta);
    refresh_draft();
    lv_label_set_text(settings_status,"Unsaved changes");
}

static void toggle_battery(lv_event_t *event)
{
    (void)event;
    product_ui_note_input();
    hmi_settings_set_battery_node(&settings,!settings.draft.battery_node);
    refresh_draft();
    lv_label_set_text(settings_status,"Unsaved changes");
}

static void toggle_solar(lv_event_t *event)
{
    (void)event;
    product_ui_note_input();
    hmi_settings_set_solar_node(&settings,!settings.draft.solar_node);
    refresh_draft();
    lv_label_set_text(settings_status,"Unsaved changes");
}

/* Energy settings: an installation part that can be shown or hidden. */
static lv_obj_t *energy_toggle_row(const char *name,const char *hint,lv_event_cb_t toggle)
{
    lv_obj_t *row=container(energy_settings,CARD,LV_FLEX_FLOW_ROW);
    lv_obj_set_size(row,lv_pct(100),LV_SIZE_CONTENT);
    lv_obj_set_flex_align(row,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    lv_obj_t *description=container(row,CARD,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_size(description,0,LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(description,1);
    label(description,name,TEXT,&lv_font_montserrat_16);
    label(description,hint,MUTED,&lv_font_montserrat_16);
    lv_obj_t *value=label(row,"",TEXT,&lv_font_montserrat_24);
    lv_obj_set_width(value,120);
    lv_obj_set_style_text_align(value,LV_TEXT_ALIGN_CENTER,0);
    action_button(row,"Change",110,toggle,NULL);
    return value;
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
    energy_overview_configure_battery(settings.effective.battery_node);
    energy_overview_configure_solar(settings.effective.solar_node);
    energy_overview_configure_grid_limit(settings.effective.grid_limit_dkw*100u);
    energy_overview_configure_phase_fuse(settings.effective.phase_fuse_a);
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
    action_button(row,change_labels[index][0],58,adjust_setting,&changes[index][0]);
    action_button(row,change_labels[index][1],58,adjust_setting,&changes[index][1]);
    setting_values[index]=label(row,"",TEXT,&lv_font_montserrat_24);
    lv_obj_set_width(setting_values[index],120);
    lv_obj_set_style_text_align(setting_values[index],LV_TEXT_ALIGN_CENTER,0);
    action_button(row,change_labels[index][2],58,adjust_setting,&changes[index][2]);
    action_button(row,change_labels[index][3],58,adjust_setting,&changes[index][3]);
}

#if CONFIG_HMI_LIVE_TELEMETRY_ONLY
static lv_obj_t *communication_screen,*communication_form;
static hmi_split_keyboard_t communication_keyboard;
enum { COMMUNICATION_TAB_COUNT=3, SENSOR_SECTION=COMMUNICATION_TAB_COUNT };
static lv_obj_t *communication_title,*communication_tab_bar;
static lv_obj_t *communication_status,*communication_apply[3],*communication_ticks[2];
static lv_obj_t *communication_fields[HMI_LIVE_FIELD_COUNT],*wifi_scan_button,*wifi_results;
static lv_obj_t *mqtt_port,*mqtt_tls;
static lv_timer_t *wifi_scan_timer;
static bool communication_dirty[2],communication_restart;
static lv_obj_t *communication_sections[SENSOR_SECTION+1],*communication_tabs[COMMUNICATION_TAB_COUNT];
static unsigned communication_section;
static int sensor_rtu_unit,sensor_rtu_bank=-1,sensor_rtu_offsets[PRODUCT_UI_SENSOR_TOPICS]={-1,-1,-1,-1,-1,-1,-1,-1,-1,-1};
static int sensor_rtu_widths[PRODUCT_UI_SENSOR_TOPICS];

void product_ui_configure_sensor_registers(int unit,int bank,const int offsets[PRODUCT_UI_SENSOR_TOPICS],
                                           const int widths[PRODUCT_UI_SENSOR_TOPICS])
{
    sensor_rtu_unit=unit;
    sensor_rtu_bank=bank;
    memcpy(sensor_rtu_offsets,offsets,sizeof sensor_rtu_offsets);
    memcpy(sensor_rtu_widths,widths,sizeof sensor_rtu_widths);
}
static char wifi_networks[16][33];
static const char *const communication_labels[HMI_LIVE_FIELD_COUNT]={
    "Wi-Fi SSID","Wi-Fi password","Broker address","MQTT username","MQTT password",
    "MQTT client ID (optional)","Source timeout (ms)","Heartbeat topic (optional)",
    "PV power topic","Grid power topic","House power topic",
    "L1 current topic","L2 current topic","L3 current topic",
    "L1 power topic","L2 power topic","L3 power topic"
};
static bool is_secret_field(unsigned i)
{
    return i==HMI_LIVE_WIFI_PASS||i==HMI_LIVE_MQTT_PASS;
}
static void hide_communication_keyboard(void)
{
    hmi_split_keyboard_hide(&communication_keyboard);
}
static void communication_focus(lv_event_t *event)
{
    lv_obj_t *field=lv_event_get_target(event);
    hmi_split_keyboard_show(&communication_keyboard,field);
    lv_obj_update_layout(communication_screen);
    lv_obj_scroll_to_view_recursive(field,LV_ANIM_OFF);
    product_ui_note_input();
}
static void clear_communication_fields(void)
{
    hide_communication_keyboard();
    lv_textarea_set_text(mqtt_port,"1883");
    lv_obj_remove_state(mqtt_tls,LV_STATE_CHECKED);
    for(unsigned i=0;i<HMI_LIVE_FIELD_COUNT;i++)
        lv_textarea_set_text(communication_fields[i],"");
}
static void disable_communication_fields(void)
{
    lv_obj_add_state(mqtt_port,LV_STATE_DISABLED);
    lv_obj_add_state(mqtt_tls,LV_STATE_DISABLED);
    for(unsigned i=0;i<3;i++)lv_obj_add_state(communication_apply[i],LV_STATE_DISABLED);
    lv_obj_add_state(wifi_scan_button,LV_STATE_DISABLED);
    for(unsigned i=0;i<HMI_LIVE_FIELD_COUNT;i++)
        lv_obj_add_state(communication_fields[i],LV_STATE_DISABLED);
}
static void discard_communication(void)
{
    hmi_live_editor_cancel();
    clear_communication_fields();
    communication_open=false;
}
static void close_communication(lv_event_t *event)
{
    (void)event;
    discard_communication();
    product_ui_note_input();
    lv_screen_load(settings_screen);
}
static void update_communication_ticks(void)
{
    for(unsigned i=0;i<2;i++)
        lv_label_set_text(communication_ticks[i],!communication_dirty[i]&&hmi_live_editor_saved(i==0)?LV_SYMBOL_OK:"");
}

static void communication_changed(lv_event_t *event)
{
    const unsigned field=(unsigned)(uintptr_t)lv_event_get_user_data(event);
    if(field>=HMI_LIVE_HEARTBEAT_MS)return;
    const unsigned section=field<HMI_LIVE_MQTT_URI?0:1;
    communication_dirty[section]=true;
    update_communication_ticks();
}

static void apply_communication(lv_event_t *event)
{
    const hmi_live_edit_group_t group=(hmi_live_edit_group_t)(uintptr_t)lv_event_get_user_data(event);
    const bool wifi=group==HMI_LIVE_EDIT_WIFI;
    const bool sensors=group==HMI_LIVE_EDIT_SENSORS;
    product_ui_note_input();
    hide_communication_keyboard();
    const unsigned start=wifi?HMI_LIVE_WIFI_SSID:sensors?HMI_LIVE_HEARTBEAT_MS:HMI_LIVE_MQTT_URI;
    const unsigned end=wifi?HMI_LIVE_MQTT_URI:sensors?HMI_LIVE_FIELD_COUNT:HMI_LIVE_HEARTBEAT_MS;
    for(unsigned i=start;i<end;i++){
        const char *value=lv_textarea_get_text(communication_fields[i]);
        char uri[sizeof(((hmi_live_config_t *)0)->mqtt_uri)];
        if(i==HMI_LIVE_MQTT_URI){
            const char *port=lv_textarea_get_text(mqtt_port);
            unsigned number=0;
            for(const char *digit=port;*digit;digit++)number=number*10+(unsigned)(*digit-'0');
            if(number<1||number>65535){
                lv_label_set_text(communication_status,"Port must be between 1 and 65535.");
                return;
            }
            if(!hmi_live_broker_uri_build(uri,sizeof uri,value,port,lv_obj_has_state(mqtt_tls,LV_STATE_CHECKED))){
                lv_label_set_text(communication_status,"Enter a valid broker IP address or hostname.");
                return;
            }
            value=uri;
        }
        if(!hmi_live_editor_set((hmi_live_field_t)i,value)){
            lv_label_set_text_fmt(communication_status,"Invalid field: %s",communication_labels[i]);
            return;
        }
    }
    switch(hmi_live_editor_apply_group(group)){
    case HMI_LIVE_EDIT_SAVED: {
        if(!sensors){
            const hmi_live_field_t password=wifi?HMI_LIVE_WIFI_PASS:HMI_LIVE_MQTT_PASS;
            lv_textarea_set_text(communication_fields[password],"");
            lv_textarea_set_placeholder_text(communication_fields[password],
                hmi_live_editor_has_secret(password)?"Stored - blank keeps password":"Enter password");
            communication_dirty[group]=false;
        }
        communication_restart=true;
        update_communication_ticks();
        const bool complete=hmi_live_editor_saved(true)&&hmi_live_editor_saved(false);
        lv_label_set_text(communication_status,complete?"Saved. Restart HMI to activate.":
                          sensors?"Sensors saved. Complete connection settings to activate.":
                          wifi?"Wi-Fi saved. Set up MQTT next.":"MQTT saved. Set up Wi-Fi next.");
        break;
    }
    case HMI_LIVE_EDIT_INVALID:
        lv_label_set_text(communication_status,sensors?
            "Check heartbeat timeout and topics. Topics must be distinct.":
            "Invalid or missing fields in this section.");
        break;
    case HMI_LIVE_EDIT_RETRY:
        lv_label_set_text(communication_status,"Save failed; previous settings verified. Retry.");
        break;
    default:
        clear_communication_fields();
        disable_communication_fields();
        update_communication_ticks();
        lv_label_set_text(communication_status,"Storage recovery required; no activation.");
        break;
    }
}

static void select_wifi_network(lv_event_t *event)
{
    const char *ssid=lv_event_get_user_data(event);
    lv_obj_t *field=communication_fields[HMI_LIVE_WIFI_SSID];
    if(strcmp(lv_textarea_get_text(field),ssid)){
        lv_textarea_set_text(field,ssid);
        lv_textarea_set_text(communication_fields[HMI_LIVE_WIFI_PASS],"");
        lv_textarea_set_placeholder_text(communication_fields[HMI_LIVE_WIFI_PASS],"Enter password");
    }
    lv_obj_add_flag(wifi_results,LV_OBJ_FLAG_HIDDEN);
    product_ui_note_input();
}

static void poll_wifi_scan(lv_timer_t *timer)
{
    const int count=hmi_live_editor_scan(false,wifi_networks,sizeof wifi_networks/sizeof wifi_networks[0]);
    if(count==-2)return;
    lv_timer_delete(timer);
    wifi_scan_timer=NULL;
    if(!communication_open)return;
    lv_obj_remove_state(wifi_scan_button,LV_STATE_DISABLED);
    if(communication_section!=HMI_TEST_WIFI)return;
    if(count<=0){
        lv_label_set_text(communication_status,count<0?"Wi-Fi scan failed. Retry.":"No Wi-Fi networks found.");
        return;
    }
    for(int i=0;i<count;i++){
        lv_obj_t *button=action_button(wifi_results,wifi_networks[i],320,select_wifi_network,wifi_networks[i]);
        lv_obj_set_width(button,lv_pct(100));
    }
    lv_obj_remove_flag(wifi_results,LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(communication_status,"Select a network or enter an SSID manually.");
}

static void start_wifi_scan(lv_event_t *event)
{
    (void)event;
    if(wifi_scan_timer)return;
    product_ui_note_input();
    hide_communication_keyboard();
    lv_obj_clean(wifi_results);
    lv_obj_add_flag(wifi_results,LV_OBJ_FLAG_HIDDEN);
    if(hmi_live_editor_scan(true,NULL,0)!=-2){
        lv_label_set_text(communication_status,"Wi-Fi scan unavailable. Retry.");
        return;
    }
    wifi_scan_timer=lv_timer_create(poll_wifi_scan,200,NULL);
    if(wifi_scan_timer){
        lv_obj_add_state(wifi_scan_button,LV_STATE_DISABLED);
        lv_label_set_text(communication_status,"Scanning Wi-Fi...");
    }
}

static void show_communication_section(unsigned section)
{
    communication_section=section;
    hide_communication_keyboard();
    for(unsigned i=0;i<=SENSOR_SECTION;i++){
        if(i==section){
            lv_obj_remove_flag(communication_sections[i],LV_OBJ_FLAG_HIDDEN);
            if(i<COMMUNICATION_TAB_COUNT)lv_obj_add_state(communication_tabs[i],LV_STATE_CHECKED);
        }else{
            lv_obj_add_flag(communication_sections[i],LV_OBJ_FLAG_HIDDEN);
            if(i<COMMUNICATION_TAB_COUNT)lv_obj_remove_state(communication_tabs[i],LV_STATE_CHECKED);
        }
    }
    lv_label_set_text(communication_status,"");
    lv_obj_scroll_to_y(communication_form,0,LV_ANIM_OFF);
}

static void switch_communication_section(lv_event_t *event)
{
    product_ui_note_input();
    show_communication_section((unsigned)(uintptr_t)lv_event_get_user_data(event));
}

static void test_communication(lv_event_t *event)
{
    const hmi_live_test_t connection=(hmi_live_test_t)(uintptr_t)lv_event_get_user_data(event);
    product_ui_note_input();
    hide_communication_keyboard();
    if(connection!=HMI_TEST_MODBUS){
        if(communication_dirty[connection]){
            lv_label_set_text(communication_status,"Apply your changes before testing.");
            return;
        }
        if(!hmi_live_editor_saved(true)||!hmi_live_editor_saved(false)){
            lv_label_set_text(communication_status,"Test checks the active connection. Save both sections to commission.");
            return;
        }
        if(communication_restart){
            lv_label_set_text(communication_status,"Restart HMI to test the saved settings.");
            return;
        }
    }
    const hmi_live_test_result_t result=hmi_live_editor_test(connection);
    lv_label_set_text(communication_status,result==HMI_TEST_UNAVAILABLE?
        "Test unavailable in this firmware.":
        connection==HMI_TEST_WIFI?
            (result==HMI_TEST_CONNECTED?"Wi-Fi connected with an IP address.":"Wi-Fi is not connected with an IP address."):
            (result==HMI_TEST_CONNECTED?"MQTT broker connected.":"MQTT broker is not connected."));
}

static void create_communication_screen(void)
{
    communication_screen=container(NULL,BACKGROUND,LV_FLEX_FLOW_COLUMN);
    lv_obj_t *header=container(communication_screen,HEADER,LV_FLEX_FLOW_ROW);
    lv_obj_set_size(header,lv_pct(100),LV_SIZE_CONTENT);
    lv_obj_set_flex_align(header,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    communication_title=label(header,"Communication Settings",TEXT,&lv_font_montserrat_24);
    lv_obj_set_flex_grow(communication_title,1);
    action_button(header,"Cancel / Back",140,close_communication,NULL);
    lv_obj_t *tabs=container(communication_screen,HEADER,LV_FLEX_FLOW_ROW);
    communication_tab_bar=tabs;
    lv_obj_set_size(tabs,lv_pct(100),LV_SIZE_CONTENT);
    static const char *const section_names[]={"Wi-Fi","MQTT","Modbus"};
    for(unsigned i=0;i<COMMUNICATION_TAB_COUNT;i++){
        communication_tabs[i]=action_button(tabs,section_names[i],130,switch_communication_section,(void *)(uintptr_t)i);
        lv_obj_set_style_bg_color(communication_tabs[i],lv_color_hex(0x225C8B),LV_STATE_CHECKED);
    }
    communication_status=label(communication_screen,"",MUTED,&lv_font_montserrat_16);
    lv_obj_set_width(communication_status,lv_pct(100));
    communication_form=container(communication_screen,CARD,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_width(communication_form,lv_pct(100));
    lv_obj_set_flex_grow(communication_form,1);
    lv_obj_add_flag(communication_form,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(communication_form,LV_DIR_VER);
    for(unsigned i=0;i<=SENSOR_SECTION;i++){
        communication_sections[i]=container(communication_form,CARD,LV_FLEX_FLOW_COLUMN);
        lv_obj_set_size(communication_sections[i],lv_pct(100),LV_SIZE_CONTENT);
    }
    wifi_scan_button=action_button(communication_sections[0],"Scan Wi-Fi networks",220,start_wifi_scan,NULL);
    wifi_results=container(communication_sections[0],CARD,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_size(wifi_results,lv_pct(100),LV_SIZE_CONTENT);
    lv_obj_add_flag(wifi_results,LV_OBJ_FLAG_HIDDEN);
    for(unsigned i=0;i<HMI_LIVE_FIELD_COUNT;i++){
        const unsigned section=i>=HMI_LIVE_HEARTBEAT_MS?SENSOR_SECTION:i>=HMI_LIVE_MQTT_URI?1:0;
        lv_obj_t *row=container(communication_sections[section],CARD,LV_FLEX_FLOW_ROW);
        lv_obj_set_size(row,lv_pct(100),LV_SIZE_CONTENT);
        lv_obj_set_style_pad_all(row,4,0);
        lv_obj_set_flex_align(row,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
        lv_obj_t *name=label(row,communication_labels[i],TEXT,&lv_font_montserrat_16);
        if(i==HMI_LIVE_MQTT_URI||i==HMI_LIVE_WIFI_SSID||i==HMI_LIVE_WIFI_PASS){
            lv_label_set_recolor(name,true);
            lv_label_set_text_fmt(name,"%s #FF6961 *#",communication_labels[i]);
        }
        lv_obj_set_width(name,220);
        lv_obj_t *field=lv_textarea_create(row);
        communication_fields[i]=field;
        lv_obj_set_size(field,0,46);
        lv_obj_set_flex_grow(field,1);
        lv_textarea_set_one_line(field,true);
        lv_textarea_set_max_length(field,hmi_live_editor_limit((hmi_live_field_t)i));
        if(is_secret_field(i)){
            lv_textarea_set_password_mode(field,true);
            lv_textarea_set_password_show_time(field,0);
        }
        lv_obj_add_event_cb(field,communication_focus,LV_EVENT_CLICKED,NULL);
        lv_obj_add_event_cb(field,communication_changed,LV_EVENT_VALUE_CHANGED,(void *)(uintptr_t)i);
        if(i>=HMI_LIVE_TOPIC_HB){
            const unsigned sensor=i-HMI_LIVE_TOPIC_HB;
            const int offset=sensor_rtu_offsets[sensor];
            const int last=offset+sensor_rtu_widths[sensor]-1;
            lv_obj_t *mapping=label(row,"",MUTED,&lv_font_montserrat_16);
            lv_obj_set_width(mapping,242);
            if(sensor_rtu_bank>=0&&sensor_rtu_unit>0&&offset>=0){
                if(last>offset)lv_label_set_text_fmt(mapping,"Modbus unit %d, regs %d–%d",
                    sensor_rtu_unit,sensor_rtu_bank+offset,sensor_rtu_bank+last);
                else lv_label_set_text_fmt(mapping,"Modbus unit %d, reg %d",sensor_rtu_unit,sensor_rtu_bank+offset);
            }else if(offset>=0){
                if(last>offset)lv_label_set_text_fmt(mapping,"Unassigned (bank +%d to +%d)",offset,last);
                else lv_label_set_text_fmt(mapping,"Unassigned (bank +%d)",offset);
            }else lv_label_set_text(mapping,"Modbus unassigned");
        }
        if(i==HMI_LIVE_MQTT_URI){
            lv_textarea_set_placeholder_text(field,"192.168.1.25 or broker.local");
            lv_obj_t *options=container(communication_sections[1],CARD,LV_FLEX_FLOW_ROW);
            lv_obj_set_size(options,lv_pct(100),LV_SIZE_CONTENT);
            lv_obj_set_style_pad_all(options,4,0);
            lv_obj_set_flex_align(options,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
            lv_obj_t *port_label=label(options,"Port #FF6961 *#",TEXT,&lv_font_montserrat_16);
            lv_label_set_recolor(port_label,true);
            lv_obj_set_width(port_label,220);
            mqtt_port=lv_textarea_create(options);
            lv_obj_set_size(mqtt_port,100,46);
            lv_textarea_set_one_line(mqtt_port,true);
            lv_textarea_set_accepted_chars(mqtt_port,"0123456789");
            lv_textarea_set_max_length(mqtt_port,5);
            lv_obj_add_event_cb(mqtt_port,communication_focus,LV_EVENT_CLICKED,NULL);
            lv_obj_add_event_cb(mqtt_port,communication_changed,LV_EVENT_VALUE_CHANGED,(void *)(uintptr_t)i);
            mqtt_tls=lv_checkbox_create(options);
            lv_checkbox_set_text(mqtt_tls,"TLS");
            lv_obj_set_style_text_color(mqtt_tls,lv_color_hex(TEXT),0);
            lv_obj_add_event_cb(mqtt_tls,communication_changed,LV_EVENT_VALUE_CHANGED,(void *)(uintptr_t)i);
        }
        if(i==HMI_LIVE_WIFI_SSID || i==HMI_LIVE_MQTT_URI)
            communication_ticks[i==HMI_LIVE_WIFI_SSID?0:1]=label(row,"",0x63D396,&lv_font_montserrat_16);
        if(i==HMI_LIVE_WIFI_PASS || i==HMI_LIVE_MQTT_CID || i==HMI_LIVE_TOPIC_L3_POWER){
            const hmi_live_edit_group_t group=i==HMI_LIVE_WIFI_PASS?HMI_LIVE_EDIT_WIFI:
                i==HMI_LIVE_MQTT_CID?HMI_LIVE_EDIT_MQTT:HMI_LIVE_EDIT_SENSORS;
            lv_obj_t *actions=container(communication_sections[section],CARD,LV_FLEX_FLOW_ROW);
            lv_obj_set_size(actions,lv_pct(100),LV_SIZE_CONTENT);
            communication_apply[group]=action_button(actions,group==HMI_LIVE_EDIT_WIFI?"Apply Wi-Fi":
                group==HMI_LIVE_EDIT_MQTT?"Apply MQTT":"Apply Sensors",160,apply_communication,(void *)(uintptr_t)group);
            if(group!=HMI_LIVE_EDIT_SENSORS)
                action_button(actions,"Test Connection",180,test_communication,(void *)(uintptr_t)section);
        }
    }
    label(communication_sections[2],"Modbus is unavailable in the live MQTT firmware.",TEXT,&lv_font_montserrat_16);
    action_button(communication_sections[2],"Test Connection",180,test_communication,(void *)(uintptr_t)HMI_TEST_MODBUS);
    hmi_split_keyboard_create(&communication_keyboard,communication_screen,192);
}
static void open_communication(lv_event_t *event)
{
    const bool sensors=lv_event_get_user_data(event)!=NULL;
    if(!communication_screen)create_communication_screen();
    const hmi_live_config_status_t loaded=hmi_live_editor_begin();
    clear_communication_fields();
    lv_obj_remove_state(mqtt_port,LV_STATE_DISABLED);
    lv_obj_remove_state(mqtt_tls,LV_STATE_DISABLED);
    for(unsigned i=0;i<3;i++)lv_obj_remove_state(communication_apply[i],LV_STATE_DISABLED);
    if(!wifi_scan_timer)lv_obj_remove_state(wifi_scan_button,LV_STATE_DISABLED);
    lv_obj_add_flag(wifi_results,LV_OBJ_FLAG_HIDDEN);
    for(unsigned i=0;i<HMI_LIVE_FIELD_COUNT;i++){
        lv_obj_t *field=communication_fields[i];
        lv_obj_remove_state(field,LV_STATE_DISABLED);
        if(is_secret_field(i)){
            lv_textarea_set_placeholder_text(field,hmi_live_editor_has_secret((hmi_live_field_t)i)?
                "Stored - blank keeps password":"Enter password");
        }else if(i==HMI_LIVE_MQTT_URI){
            char host[sizeof(((hmi_live_config_t *)0)->mqtt_uri)],port[6];
            bool tls;
            if(hmi_live_broker_uri_split(hmi_live_editor_text(HMI_LIVE_MQTT_URI),host,sizeof host,port,&tls)){
                lv_textarea_set_text(field,host);
                lv_textarea_set_text(mqtt_port,port);
                if(tls)lv_obj_add_state(mqtt_tls,LV_STATE_CHECKED);
            }
        }else lv_textarea_set_text(field,hmi_live_editor_text((hmi_live_field_t)i));
    }
    communication_dirty[0]=communication_dirty[1]=false;
    update_communication_ticks();
    lv_label_set_text(communication_title,sensors?"Sensors":"Communication Settings");
    if(sensors)lv_obj_add_flag(communication_tab_bar,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_remove_flag(communication_tab_bar,LV_OBJ_FLAG_HIDDEN);
    show_communication_section(sensors?SENSOR_SECTION:HMI_TEST_WIFI);
    if(loaded==HMI_LIVE_CONFIG_FAILED){
        disable_communication_fields();
        lv_label_set_text(communication_status,"Storage recovery required; editing unavailable.");
    }else lv_label_set_text(communication_status,sensors?"MQTT topics are optional. Modbus registers are read-only here.":
        loaded==HMI_LIVE_CONFIG_LOADED?"Green checks indicate saved settings.":"Set up Wi-Fi and MQTT separately.");
    communication_open=true;
    product_ui_note_input();
    lv_screen_load(communication_screen);
    lv_obj_scroll_to_y(communication_form,0,LV_ANIM_OFF);
}
#endif

static void create_settings(void)
{
    settings_screen=container(NULL,BACKGROUND,LV_FLEX_FLOW_COLUMN);
    /* Navigation plus Energy rows exceed the 448 px canvas: scroll, keep Apply reachable. */
    lv_obj_add_flag(settings_screen,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(settings_screen,LV_DIR_VER);
    lv_obj_t *header=container(settings_screen,HEADER,LV_FLEX_FLOW_ROW);
    lv_obj_set_size(header,lv_pct(100),LV_SIZE_CONTENT);
    settings_title=label(header,"Settings",TEXT,&lv_font_montserrat_24);
    lv_obj_set_flex_grow(settings_title,1);
    label(header,"MANUAL",HOUSE,&lv_font_montserrat_16);

    label(settings_screen,"Global navigation",TEXT,&lv_font_montserrat_24);
    setting_row(settings_screen,0,"AUTO interval","1 - 3600 seconds");
    setting_row(settings_screen,1,"MANUAL timeout","1 - 86400 seconds");
    energy_settings=container(settings_screen,BACKGROUND,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_size(energy_settings,lv_pct(100),LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(energy_settings,0,0);
    label(energy_settings,"Energy",TEXT,&lv_font_montserrat_24);
    solar_value=energy_toggle_row("Solar plant","Hide it if the installation has no PV",toggle_solar);
    battery_value=energy_toggle_row("Battery storage","Show the battery node in the energy flow",
                                    toggle_battery);
    setting_row(energy_settings,2,"Grid connection limit","Flow dots are densest at this power, 1.0 - 100.0 kW");
    setting_row(energy_settings,3,"Phase fuse","Main fuse per phase for the PHASES card, 6 - 63 A");
    settings_status=label(settings_screen,"",MUTED,&lv_font_montserrat_16);
    lv_obj_set_width(settings_status,lv_pct(100));
    lv_obj_t *actions=container(settings_screen,HEADER,LV_FLEX_FLOW_ROW);
    lv_obj_set_size(actions,lv_pct(100),LV_SIZE_CONTENT);
    lv_obj_set_flex_align(actions,LV_FLEX_ALIGN_END,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
#if CONFIG_HMI_LIVE_TELEMETRY_ONLY
    action_button(actions,"Communication",180,open_communication,NULL);
    action_button(actions,"Sensors",130,open_communication,(void *)(uintptr_t)SENSOR_SECTION);
#endif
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

static void select_view(lv_event_t *event)
{
    const unsigned page = (unsigned)(uintptr_t)lv_event_get_user_data(event);
    hmi_dashboard_dismiss_details(&dashboards);
    hmi_nav_select(&nav, page, lv_tick_get());
    apply_navigation();
}

static const char *const view_icons[VIEW_COUNT] = {
    [ENERGY_PAGE] = LV_SYMBOL_CHARGE,
#if CONFIG_HMI_ENABLE_WATER
    [WATER_PAGE] = LV_SYMBOL_TINT,
#endif
#if CONFIG_HMI_ENABLE_HEATING
    [HEATING_PAGE] = LV_SYMBOL_PLUS,
#endif
#if CONFIG_HMI_ENABLE_VRF
    [VRF_PAGE] = LV_SYMBOL_REFRESH,
#endif
    [CABINET_PAGE] = LV_SYMBOL_LIST,
    [DIAGNOSTICS_PAGE] = LV_SYMBOL_WARNING,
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
    lv_obj_set_size(canvas, 800, 448);
    lv_obj_set_style_pad_all(canvas, 0, 0);
    lv_obj_set_style_pad_gap(canvas, 0, 0);
    /* 448 logical rows mapped to 480 native rows, in LVGL 8.8 units. */
    lv_obj_set_style_transform_scale_y(canvas, 274, 0);
    d->build(canvas);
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
    settings.effective=(hmi_settings_t){CONFIG_HMI_AUTO_INTERVAL_S,CONFIG_HMI_MANUAL_TIMEOUT_S,false,true,
                                      HMI_GRID_LIMIT_DEFAULT,HMI_PHASE_FUSE_DEFAULT};
    store_status=hmi_settings_load(&settings.effective);
    energy_overview_configure_battery(settings.effective.battery_node);
    energy_overview_configure_solar(settings.effective.solar_node);
    energy_overview_configure_grid_limit(settings.effective.grid_limit_dkw*100u);
    energy_overview_configure_phase_fuse(settings.effective.phase_fuse_a);
    create_settings();
    if(!hmi_nav_init(&nav,(unsigned)hmi_dashboard_count(&dashboards),
                     settings.effective.auto_seconds*1000u,
                     settings.effective.manual_seconds*1000u,lv_tick_get())){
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

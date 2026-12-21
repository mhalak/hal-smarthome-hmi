#include "settings_view.h"
#include "ui_widgets.h"
#include "product_ui.h"
#include "hmi_settings_store.h"
#include "sdkconfig.h"
#if (CONFIG_HMI_LIVE_TELEMETRY_ONLY || CONFIG_HMI_GATEWAY_VALVE)
#include "connection_view.h"
#endif

static settings_committed_fn on_commit;
static hmi_settings_session_t settings;
static hmi_store_status_t store_status;
static lv_obj_t *settings_screen,*settings_title,*settings_status,*setting_values[4];
static lv_obj_t *energy_settings,*battery_value,*solar_value;

bool settings_view_is_open(void)
{
    return settings.open;
}

void settings_view_dismiss(void)
{
#if (CONFIG_HMI_LIVE_TELEMETRY_ONLY || CONFIG_HMI_GATEWAY_VALVE)
    connection_view_dismiss();
#endif
    if(settings.open)hmi_settings_discard(&settings);
}

static void refresh_draft(void)
{
    lv_label_set_text_fmt(setting_values[0],"%lu s",(unsigned long)settings.draft.auto_seconds);
    lv_label_set_text_fmt(setting_values[1],"%lu s",(unsigned long)settings.draft.manual_seconds);
    lv_label_set_text_fmt(setting_values[2],"%lu.%lu kW",(unsigned long)(settings.draft.grid_limit_dkw/10u),
                          (unsigned long)(settings.draft.grid_limit_dkw%10u));
    lv_label_set_text_fmt(setting_values[3],"%lu A",(unsigned long)settings.draft.phase_fuse_a);
    lv_label_set_text(battery_value,settings.draft.battery_node?"Installed":"Absent");
    lv_label_set_text(solar_value,settings.draft.solar_node?"Installed":"Absent");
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

void settings_view_open(const char *page_name, bool show_energy)
{
    hmi_settings_begin(&settings);
    product_ui_note_input();
    lv_label_set_text_fmt(settings_title,"%s settings",page_name);
    lv_label_set_text(settings_status,storage_message());
    /* Contextual: the Energy section only appears in Energy settings. */
    if(show_energy)lv_obj_remove_flag(energy_settings,LV_OBJ_FLAG_HIDDEN);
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

/* Energy settings: toggle telemetry; the illustration stays in place. */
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
    on_commit(settings.effective);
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

hmi_settings_t settings_view_create(settings_committed_fn committed)
{
    on_commit=committed;
    settings.effective=(hmi_settings_t){CONFIG_HMI_AUTO_INTERVAL_S,CONFIG_HMI_MANUAL_TIMEOUT_S,false,true,
                                      HMI_GRID_LIMIT_DEFAULT,HMI_PHASE_FUSE_DEFAULT};
    store_status=hmi_settings_load(&settings.effective);

    settings_screen=container(NULL,BACKGROUND,LV_FLEX_FLOW_COLUMN);
    /* Navigation plus Energy rows exceed the available height: scroll, keep Apply reachable. */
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
    solar_value=energy_toggle_row("Solar plant","Use PV readings when installed",toggle_solar);
    battery_value=energy_toggle_row("Battery storage","Use storage readings when installed",
                                    toggle_battery);
    setting_row(energy_settings,2,"Grid connection limit","Flow dots are densest at this power, 1.0 - 100.0 kW");
    setting_row(energy_settings,3,"Phase fuse","Main fuse per phase for the PHASES card, 6 - 63 A");
    settings_status=label(settings_screen,"",MUTED,&lv_font_montserrat_16);
    lv_obj_set_width(settings_status,lv_pct(100));
    lv_obj_t *actions=container(settings_screen,HEADER,LV_FLEX_FLOW_ROW);
    lv_obj_set_size(actions,lv_pct(100),LV_SIZE_CONTENT);
    lv_obj_set_flex_align(actions,LV_FLEX_ALIGN_END,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
#if (CONFIG_HMI_LIVE_TELEMETRY_ONLY || CONFIG_HMI_GATEWAY_VALVE)
    connection_view_add_actions(actions,settings_screen);
#endif
    action_button(actions,"Cancel",120,cancel_settings,NULL);
    action_button(actions,"Apply",120,apply_settings,NULL);
    return settings.effective;
}

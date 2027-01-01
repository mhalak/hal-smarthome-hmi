#include "settings_view.h"
#include "settings_widgets.h"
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
static lv_obj_t *form,*energy_settings,*installed_sources;
enum { SOLAR=1, BATTERY=2 };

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
    if(installed_sources)lv_dropdown_close(installed_sources);
}

static void refresh_draft(void)
{
    lv_label_set_text_fmt(setting_values[0],"%lu s",(unsigned long)settings.draft.auto_seconds);
    lv_label_set_text_fmt(setting_values[1],"%lu s",(unsigned long)settings.draft.manual_seconds);
    lv_label_set_text_fmt(setting_values[2],"%lu.%lu kW",(unsigned long)(settings.draft.grid_limit_dkw/10u),
                          (unsigned long)(settings.draft.grid_limit_dkw%10u));
    lv_label_set_text_fmt(setting_values[3],"%lu A",(unsigned long)settings.draft.phase_fuse_a);
    lv_dropdown_set_selected(installed_sources,(settings.draft.solar_node?SOLAR:0) |
                                              (settings.draft.battery_node?BATTERY:0));
}

static const char *storage_message(void)
{
    switch(store_status){
        case HMI_STORE_LOADED:return "Stored configuration";
        case HMI_STORE_DEFAULTS:return "Using defaults";
        case HMI_STORE_BAD_RECORD:return "Invalid record. Using defaults.";
        default:return "Storage unavailable. Cannot save.";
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
    lv_obj_scroll_to_y(form,0,LV_ANIM_OFF);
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

static void select_sources(lv_event_t *event)
{
    const uint32_t selection=lv_dropdown_get_selected(lv_event_get_target(event));
    product_ui_note_input();
    hmi_settings_set_solar_node(&settings,(selection & SOLAR)!=0);
    hmi_settings_set_battery_node(&settings,(selection & BATTERY)!=0);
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
            "Invalid configuration":"Save failed. Previous settings kept.");
        return;
    }
    store_status=HMI_STORE_LOADED;
    on_commit(settings.effective);
    product_ui_note_input();
}

static void setting_row(lv_obj_t *parent,unsigned index,const char *name,const char *hint)
{
    lv_obj_t *row=settings_row(parent);
    settings_caption(row,name,hint,false);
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
    lv_obj_set_style_pad_all(settings_screen,8,0);
    lv_obj_set_style_pad_gap(settings_screen,4,0);
    lv_obj_t *header=container(settings_screen,HEADER,LV_FLEX_FLOW_ROW);
    lv_obj_set_size(header,lv_pct(100),48);
    lv_obj_set_style_pad_ver(header,4,0);
    lv_obj_set_flex_align(header,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
    settings_title=label(header,"Settings",TEXT,&lv_font_montserrat_24);
    lv_obj_set_flex_grow(settings_title,1);
    settings_status=label(header,"",MUTED,&lv_font_montserrat_14);
    lv_obj_set_style_margin_right(settings_status,12,0);
    label(header,"MANUAL",HOUSE,&lv_font_montserrat_16);

    form=container(settings_screen,BACKGROUND,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_size(form,lv_pct(100),0);
    lv_obj_set_flex_grow(form,1);
    lv_obj_set_style_pad_all(form,0,0);
    lv_obj_set_style_pad_gap(form,4,0);
    lv_obj_add_flag(form,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(form,LV_DIR_VER);
    label(form,"Navigation",HOUSE,&lv_font_montserrat_16);
    setting_row(form,0,"AUTO interval","Time on each page in AUTO (1 - 3600 s).");
    setting_row(form,1,"MANUAL timeout","Return to AUTO after inactivity (1 - 86400 s).");
    energy_settings=container(form,BACKGROUND,LV_FLEX_FLOW_COLUMN);
    lv_obj_set_size(energy_settings,lv_pct(100),LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(energy_settings,0,0);
    lv_obj_set_style_pad_gap(energy_settings,4,0);
    label(energy_settings,"Energy",HOUSE,&lv_font_montserrat_16);
    lv_obj_t *row=settings_row(energy_settings);
    settings_caption(row,"Installed sources","Use readings from these sources. All icons stay visible.",false);
    installed_sources=settings_dropdown(row,"Grid only\nGrid + solar\nGrid + battery\nGrid + solar + battery",384);
    lv_obj_add_event_cb(installed_sources,select_sources,LV_EVENT_VALUE_CHANGED,NULL);
    setting_row(energy_settings,2,"Grid connection limit","Flow dots are closest at this load (1 - 100 kW).");
    setting_row(energy_settings,3,"Phase fuse","Sets the load scale for each phase (6 - 63 A).");
    lv_obj_t *actions=container(settings_screen,HEADER,LV_FLEX_FLOW_ROW);
    lv_obj_set_size(actions,lv_pct(100),LV_SIZE_CONTENT);
    lv_obj_set_style_pad_ver(actions,6,0);
    lv_obj_set_flex_align(actions,LV_FLEX_ALIGN_END,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
#if (CONFIG_HMI_LIVE_TELEMETRY_ONLY || CONFIG_HMI_GATEWAY_VALVE)
    connection_view_add_actions(actions,settings_screen);
    lv_obj_t *gap=lv_obj_create(actions);
    lv_obj_remove_style_all(gap);
    lv_obj_set_size(gap,0,1);
    lv_obj_set_flex_grow(gap,1);
#endif
    action_button(actions,"Cancel",120,cancel_settings,NULL);
    lv_obj_t *apply=action_button(actions,"Apply",120,apply_settings,NULL);
    lv_obj_set_style_bg_color(apply,lv_color_hex(0x126694),0);
    return settings.effective;
}

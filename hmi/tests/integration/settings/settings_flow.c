/* Exercise the firmware views with real LVGL events and synthetic storage. */
#include "lvgl.h"
#include "settings_view.h"
#include "hmi_settings_store.h"
#include "hmi_live_editor.h"
#include "product_ui.h"
#include <assert.h>
#include <string.h>

static bool save_ok;
static unsigned commits, polls;
static hmi_settings_t effective;

void product_ui_note_input(void) {}

hmi_store_status_t hmi_settings_load(hmi_settings_t *value)
{
    value->auto_seconds = 42;
    return HMI_STORE_LOADED;
}

bool hmi_settings_save(void *context, hmi_settings_t value)
{
    (void)context;
    assert(value.auto_seconds == 43);
    return save_ok;
}

static void committed(hmi_settings_t value)
{
    effective = value;
    ++commits;
}

static uint8_t selector[8]={'H','T','R','1',0,17,4,1};
static unsigned link_writes;

static hmi_storage_result_t read_settings(void *ctx, const char *ns, const char *key,
                                       uint8_t *out, size_t cap, size_t *written)
{
    (void)ctx;
    if(!strcmp(ns,"comm") && !strcmp(key,"live_link")){
        assert(cap>=sizeof selector);
        memcpy(out,selector,sizeof selector);
        *written=sizeof selector;
        return HMI_STORAGE_OK;
    }
    return HMI_STORAGE_NOT_FOUND;
}

static hmi_storage_result_t commit_link(void *ctx,const char *ns,const char *key,
                                        const uint8_t *data,size_t size)
{
    (void)ctx;
    assert(!strcmp(ns,"comm") && !strcmp(key,"live_link") && size==sizeof selector);
    memcpy(selector,data,size);
    ++link_writes;
    return HMI_STORAGE_OK;
}

static int scan(bool start, char (*names)[33], size_t capacity)
{
    if (start) return -2;
    assert(capacity);
    ++polls;
    strcpy(names[0], "Example network");
    return 1;
}

static lv_obj_t *find_label(lv_obj_t *obj, const char *text)
{
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) return NULL;
    if (lv_obj_check_type(obj, &lv_label_class) && !strcmp(lv_label_get_text(obj), text))
        return obj;
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i) {
        lv_obj_t *found = find_label(lv_obj_get_child(obj, i), text);
        if (found) return found;
    }
    return NULL;
}

static void click(const char *text)
{
    lv_obj_t *label = find_label(lv_screen_active(), text);
    assert(label);
    lv_obj_t *button = lv_obj_get_parent(label);
    assert(lv_obj_check_type(button, &lv_button_class));
    assert(!lv_obj_has_state(button, LV_STATE_DISABLED));
    lv_obj_send_event(button, LV_EVENT_CLICKED, NULL);
}

static void finish_scan(void)
{
    lv_tick_inc(250);
    lv_timer_handler();
}

static lv_obj_t *option(const char *title)
{
    lv_obj_t *screen=lv_screen_active();
    lv_obj_update_layout(screen);
    lv_obj_t *name=find_label(screen,title);
    assert(name);
    lv_obj_t *caption=lv_obj_get_parent(name);
    lv_obj_t *hint=lv_obj_get_child(caption,1);
    assert(hint && lv_obj_check_type(hint,&lv_label_class) && *lv_label_get_text(hint));
    assert(lv_obj_get_y(hint)>lv_obj_get_y2(name));
    assert(lv_obj_get_style_text_font(hint,0)->line_height<lv_obj_get_style_text_font(name,0)->line_height);
    assert(lv_obj_get_scroll_right(caption)==0);
    lv_obj_t *row=lv_obj_get_parent(caption);
    assert(lv_obj_get_scroll_right(row)==0);
    return lv_obj_get_child(row,-1);
}

static void check_sources_round_trip(void)
{
    for(unsigned i=0;i<4;i++){
        settings_view_open("Energy",true);
        lv_obj_t *sources=option("Installed sources");
        lv_dropdown_set_selected(sources,i);
        lv_obj_send_event(sources,LV_EVENT_VALUE_CHANGED,NULL);
        click("Apply");
        assert(!settings_view_is_open() && effective.auto_seconds==43);
        assert(effective.solar_node==(i==1 || i==3));
        assert(effective.battery_node==(i==2 || i==3));
        settings_view_open("Energy",true);
        assert(lv_dropdown_get_selected(sources)==i);
        lv_dropdown_open(sources);
        settings_view_dismiss();
        assert(!lv_dropdown_is_open(sources));
    }
}

static void check_energy_options(void)
{
    lv_obj_t *screen=lv_screen_active();
    assert(!find_label(screen,"Solar plant") && !find_label(screen,"Battery storage"));
    option("AUTO interval");
    option("MANUAL timeout");
    option("Grid connection limit");
    option("Phase fuse");
    lv_obj_t *sources=option("Installed sources");
    assert(lv_obj_check_type(sources,&lv_dropdown_class));
    assert(!strcmp(lv_dropdown_get_options(sources),"Grid only\nGrid + solar\nGrid + battery\nGrid + solar + battery"));
    assert(lv_dropdown_get_selected(sources)==1);
    assert(lv_obj_is_visible(find_label(screen,"Apply")));
    assert(lv_obj_get_scroll_bottom(lv_obj_get_parent(find_label(screen,"Navigation")))<=0);
    lv_dropdown_set_selected(sources,2);
    lv_obj_send_event(sources,LV_EVENT_VALUE_CHANGED,NULL);
    assert(find_label(screen,"Unsaved changes"));
    assert(effective.solar_node && !effective.battery_node);
}

static void check_energy_format(void)
{
    lv_obj_t *screen=lv_screen_active();
    lv_obj_t *toggle=option("Use Modbus RTU");
    assert(lv_obj_check_type(toggle,&lv_switch_class));
    assert(!find_label(screen,"Energy format") && !find_label(screen,"Address"));
    assert(!find_label(screen,"Baud") && !find_label(screen,"Parity"));
    assert(!find_label(screen,"Test Connection"));
    lv_obj_add_state(toggle,LV_STATE_CHECKED);
    lv_obj_send_event(toggle,LV_EVENT_VALUE_CHANGED,NULL);
    lv_obj_t *format=option("Energy format");
    assert(lv_obj_check_type(format,&lv_dropdown_class) && lv_dropdown_get_selected(format)==0);
    option("Address");
    option("Baud");
    option("Parity");
    assert(find_label(screen,"Test Connection"));
    assert(lv_obj_has_state(lv_obj_get_parent(find_label(screen,"Apply source")),LV_STATE_DISABLED));
    hmi_live_editor_bind_rtu(true);
    lv_obj_send_event(toggle,LV_EVENT_VALUE_CHANGED,NULL);
    lv_dropdown_set_selected(format,1);
    click("Apply source");
    assert(link_writes==1 && !memcmp(selector,"HTR2",4) && selector[4]==1);
    click("Cancel / Back");
    click("Communication");
    click("Modbus");
    assert(lv_dropdown_get_selected(format)==1 && lv_obj_has_state(toggle,LV_STATE_CHECKED));
    lv_obj_remove_state(toggle,LV_STATE_CHECKED);
    lv_obj_send_event(toggle,LV_EVENT_VALUE_CHANGED,NULL);
    assert(!find_label(screen,"Address") && !find_label(screen,"Energy format"));
    click("Apply source");
    assert(link_writes==2 && !memcmp(selector,"HTR2",4) && !selector[4] && selector[5]==17);
    hmi_live_editor_bind_rtu(false);
}

int main(void)
{
    lv_init();
    lv_display_t *display = lv_display_create(800, 480);
    lv_timer_pause(lv_display_get_refr_timer(display));
    const hmi_storage_port_t storage = {.read = read_settings,.commit=commit_link};
    hmi_live_editor_bind(&storage);
    hmi_live_editor_bind_scanner(scan);
    effective = settings_view_create(committed);
    assert(effective.auto_seconds == 42 && !settings_view_is_open());

    settings_view_open("Energy", true);
    check_energy_options();
    click("+1");
    click("Apply");
    assert(settings_view_is_open() && !commits);
    assert(lv_dropdown_get_selected(option("Installed sources"))==2);
    save_ok = true;
    click("Apply");
    assert(!settings_view_is_open() && commits == 1 && effective.auto_seconds == 43);
    assert(effective.battery_node && !effective.solar_node);

    settings_view_open("Cabinet", false);
    assert(!find_label(lv_screen_active(), "Installed sources"));
    assert(!find_label(lv_screen_active(), "Phase fuse"));
    click("+1");
    click("Sensors");
    option("Energy topic");
    option("Source timeout (ms)");
    click("Cancel / Back");
    assert(find_label(lv_screen_active(), "44 s"));
    click("Communication");
    option("Wi-Fi SSID #FF6961 *#");
    option("Wi-Fi password #FF6961 *#");
    click("MQTT");
    option("Broker address #FF6961 *#");
    option("Port #FF6961 *#");
    option("TLS");
    option("MQTT username");
    option("MQTT password");
    lv_obj_t *client=option("MQTT client ID");
    lv_obj_send_event(client,LV_EVENT_CLICKED,NULL);
    lv_obj_update_layout(lv_screen_active());
    assert(lv_obj_is_visible(client) && lv_obj_is_visible(find_label(lv_screen_active(),"MQTT client ID")));
    click("Modbus");
    assert(find_label(lv_screen_active(), "Use Modbus RTU"));
    assert(find_label(lv_screen_active(), "Apply source"));
    check_energy_format();
    click("Wi-Fi");
    click("Scan Wi-Fi networks");
    settings_view_dismiss(); /* MANUAL timeout */
    assert(!settings_view_is_open());
    assert(!hmi_live_editor_set(HMI_LIVE_WIFI_SSID, "closed"));

    settings_view_open("Energy", true);
    assert(find_label(lv_screen_active(), "43 s"));
    lv_obj_t *sources=option("Installed sources");
    assert(lv_dropdown_get_selected(sources)==2);
    lv_dropdown_set_selected(sources,3);
    lv_obj_send_event(sources,LV_EVENT_VALUE_CHANGED,NULL);
    click("Communication");
    finish_scan();
    assert(!find_label(lv_screen_active(), "Example network"));
    click("Scan Wi-Fi networks");
    finish_scan();
    assert(polls == 2 && find_label(lv_screen_active(), "Example network"));
    click("Cancel / Back");
    click("Cancel");
    assert(!settings_view_is_open() && commits == 1);
    settings_view_open("Energy", true);
    assert(lv_dropdown_get_selected(option("Installed sources"))==2);
    click("Communication");
    click("Scan Wi-Fi networks");
    click("Cancel / Back");
    hmi_live_editor_bind(NULL); /* Storage recovery must keep scanning disabled. */
    click("Communication");
    finish_scan();
    lv_obj_t *scan_label = find_label(lv_screen_active(), "Scan Wi-Fi networks");
    assert(scan_label && lv_obj_has_state(lv_obj_get_parent(scan_label), LV_STATE_DISABLED));
    click("Modbus");
    assert(lv_obj_has_state(option("Use Modbus RTU"),LV_STATE_DISABLED));
    settings_view_dismiss();
    check_sources_round_trip();
    lv_deinit();
    return 0;
}

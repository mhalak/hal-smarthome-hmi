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

static hmi_storage_result_t empty_read(void *ctx, const char *ns, const char *key,
                                       uint8_t *out, size_t cap, size_t *written)
{
    (void)ctx; (void)ns; (void)key; (void)out; (void)cap; (void)written;
    return HMI_STORAGE_NOT_FOUND;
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

int main(void)
{
    lv_init();
    lv_display_t *display = lv_display_create(800, 480);
    lv_timer_pause(lv_display_get_refr_timer(display));
    const hmi_storage_port_t storage = {.read = empty_read};
    hmi_live_editor_bind(&storage);
    hmi_live_editor_bind_scanner(scan);
    effective = settings_view_create(committed);
    assert(effective.auto_seconds == 42 && !settings_view_is_open());

    settings_view_open("Energy", true);
    assert(find_label(lv_screen_active(), "Battery storage"));
    click("+1");
    click("Apply");
    assert(settings_view_is_open() && !commits);
    save_ok = true;
    click("Apply");
    assert(!settings_view_is_open() && commits == 1 && effective.auto_seconds == 43);

    settings_view_open("Cabinet", false);
    assert(!find_label(lv_screen_active(), "Battery storage"));
    click("+1");
    click("Sensors");
    assert(find_label(lv_screen_active(), "Energy topic"));
    click("Cancel / Back");
    assert(find_label(lv_screen_active(), "44 s"));
    click("Communication");
    click("Modbus");
    assert(find_label(lv_screen_active(), "Use Modbus RTU"));
    assert(find_label(lv_screen_active(), "Apply source"));
    click("Wi-Fi");
    click("Scan Wi-Fi networks");
    settings_view_dismiss(); /* MANUAL timeout */
    assert(!settings_view_is_open());
    assert(!hmi_live_editor_set(HMI_LIVE_WIFI_SSID, "closed"));

    settings_view_open("Energy", true);
    assert(find_label(lv_screen_active(), "43 s"));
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
    click("Communication");
    click("Scan Wi-Fi networks");
    click("Cancel / Back");
    hmi_live_editor_bind(NULL); /* Storage recovery must keep scanning disabled. */
    click("Communication");
    finish_scan();
    lv_obj_t *scan_label = find_label(lv_screen_active(), "Scan Wi-Fi networks");
    assert(scan_label && lv_obj_has_state(lv_obj_get_parent(scan_label), LV_STATE_DISABLED));
    settings_view_dismiss();
    lv_deinit();
    return 0;
}

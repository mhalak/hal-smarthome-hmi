#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#include "hmi_view_header.h"
#include "hmi_panel_geometry.h"
#include <stdbool.h>
#include <time.h>

/* Use the existing dashboard face for mode and connection status. */
LV_FONT_DECLARE(hmi_roboto_12)
LV_FONT_DECLARE(hmi_roboto_18)

/* Geometry from the 800 x 480 reference artwork. Touch targets stay at
 * least 36 x 43 px although the glyphs are small. */
enum {
    HEADER_BG = 0x202B37, PRESSED = 0x344251, TEXT = 0xFFFFFF, DIM = 0xBAC8D6,
    /* Selected page: a frame a little lighter than the header. */
    SELECTED_BG = 0x2E3D4D, SELECTED_BORDER = 0x4A5D71,
    TOUCH = 44, TOUCH_NARROW = 36, ONLINE = 0x65D2A7
};
#include "dashboard_icons.inc"
#include "dashboard_caption.inc"

static const lv_image_dsc_t *const badges[] = {
    [HMI_BADGE_ENERGY] = &energyBadge, [HMI_BADGE_WATER] = &waterBadge,
    [HMI_BADGE_HEATING] = &heatingBadge, [HMI_BADGE_VRF] = &vrfBadge,
    [HMI_BADGE_CABINET] = &cabinetBadge, [HMI_BADGE_DIAGNOSTICS] = &diagnosticsBadge
};

static lv_obj_t *illustration(lv_obj_t *parent, const lv_image_dsc_t *source)
{
    lv_obj_t *icon = lv_image_create(parent);
    lv_image_set_src(icon, source);
    lv_obj_remove_flag(icon, LV_OBJ_FLAG_CLICKABLE);
    return icon;
}

static lv_obj_t *header_label(lv_obj_t *header, const char *text, uint32_t color,
                              const lv_font_t *font, int32_t x)
{
    lv_obj_t *item = lv_label_create(header);
    hmi_panel_glyph(item);
    lv_label_set_text(item, text);
    lv_obj_set_style_text_color(item, lv_color_hex(color), 0);
    lv_obj_set_style_text_font(item, font, 0);
    lv_obj_set_pos(item, x, (HMI_VIEW_HEADER_HEIGHT - lv_font_get_line_height(font)) / 2);
    return item;
}

static void header_button(lv_obj_t *header, const char *symbol, int32_t x, int32_t width,
                          lv_event_cb_t callback, void *context)
{
    lv_obj_t *button = lv_button_create(header);
    lv_obj_remove_style_all(button);
    lv_obj_set_pos(button, x, 0);
    lv_obj_set_size(button, width, HMI_VIEW_HEADER_HEIGHT);
    lv_obj_set_style_bg_color(button, lv_color_hex(PRESSED), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(button, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_t *glyph = symbol ? lv_label_create(button) : illustration(button, &settingsBadge);
    if (symbol) {
        hmi_panel_glyph(glyph);
        lv_label_set_text(glyph, symbol);
        lv_obj_set_style_text_color(glyph, lv_color_hex(TEXT), 0);
        lv_obj_set_style_text_font(glyph, &lv_font_montserrat_20, 0);
    }
    lv_obj_center(glyph);
    if (callback) lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, context);
}

static void show_when(lv_obj_t *icon, bool show)
{
    if (!icon) return;
    if (show && lv_obj_has_flag(icon, LV_OBJ_FLAG_HIDDEN)) lv_obj_remove_flag(icon, LV_OBJ_FLAG_HIDDEN);
    else if (!show && !lv_obj_has_flag(icon, LV_OBJ_FLAG_HIDDEN)) lv_obj_add_flag(icon, LV_OBJ_FLAG_HIDDEN);
}

/* One non-interactive 26 x 22 slot. Dim arcs preserve the Wi-Fi silhouette
 * even when only the centre dot is lit. */
static void draw_wifi(lv_event_t *event)
{
    const hmi_view_header_connectivity_t *status = lv_event_get_user_data(event);
    const hmi_wifi_level_t level = status->level;
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_area_t box;
    lv_obj_get_coords(lv_event_get_target(event), &box);
    const int32_t x = box.x1 + 13, y = box.y1 + 17;
    const uint32_t active = level == HMI_WIFI_WEAK ? 0xFF947A :
                            level == HMI_WIFI_FAIR ? 0xFFD166 : ONLINE;
    const uint32_t inactive = level == HMI_WIFI_UNKNOWN ? DIM : 0x566C80;
    lv_draw_arc_dsc_t arc;
    lv_draw_arc_dsc_init(&arc);
    arc.center.x = x;
    arc.center.y = y;
    arc.start_angle = 222;
    arc.end_angle = 318;
    arc.width = 3;
    arc.rounded = 1;
    for (int i = 1; i <= 3; ++i) {
        arc.radius = 1 + 5 * i;
        arc.color = lv_color_hex((int)level - HMI_WIFI_WEAK >= i ? active : inactive);
        lv_draw_arc(layer, &arc);
    }

    lv_draw_rect_dsc_t dot;
    lv_draw_rect_dsc_init(&dot);
    dot.bg_color = lv_color_hex(level >= HMI_WIFI_WEAK ? active : inactive);
    dot.radius = LV_RADIUS_CIRCLE;
    lv_area_t area = {x - 2, y - 1, x + 1, y + 2};
    lv_draw_rect(layer, &dot, &area);
    if (level == HMI_WIFI_OFFLINE) {
        lv_draw_line_dsc_t slash;
        lv_draw_line_dsc_init(&slash);
        slash.color = lv_color_hex(0xFF766E);
        slash.width = 3;
        slash.round_start = slash.round_end = 1;
        slash.p1.x = x - 9;
        slash.p1.y = y - 15;
        slash.p2.x = x + 8;
        slash.p2.y = y + 2;
        lv_draw_line(layer, &slash);
    }
}

/* Europe/Zagreb uses CET and CEST. The EU transitions are at 01:00 UTC
 * on the last Sundays of March and October. Keep history and logs in UTC. */
static bool zagreb_summer_time(const struct tm *utc)
{
    if (utc->tm_mon != 2 && utc->tm_mon != 9)
        return utc->tm_mon > 2 && utc->tm_mon < 9;
    const int sunday = utc->tm_mday - utc->tm_wday;
    const bool switched = sunday >= 25 && (utc->tm_wday != 0 || utc->tm_hour >= 1);
    return utc->tm_mon == 2 ? switched : !switched;
}

void hmi_view_header_set_clock(hmi_view_header_connectivity_t *s, int64_t utc_ms)
{
    const int64_t minute = utc_ms > 0 ? utc_ms / 60000 : -1;
    if (!s || !s->clock || s->utc_minute == minute) return;
    s->utc_minute = minute;
    const time_t stamp = (time_t)(utc_ms / 1000);
    struct tm utc;
#ifdef _WIN32
    const bool valid = minute >= 0 && gmtime_s(&utc, &stamp) == 0;
#else
    const bool valid = minute >= 0 && gmtime_r(&stamp, &utc) != NULL;
#endif
    if (!valid) {
        lv_label_set_text(s->clock, "--:--");
        return;
    }
    const int hour = (utc.tm_hour + (zagreb_summer_time(&utc) ? 2 : 1)) % 24;
    lv_label_set_text_fmt(s->clock, "%02d:%02d", hour, utc.tm_min);
}

void hmi_view_header_set_age(hmi_view_header_connectivity_t *s,unsigned seconds)
{
    if(!s || !s->age || seconds==s->age_seconds)return;
    s->age_seconds=seconds;
    const bool warning=seconds>=15;
    const bool offline=seconds>60;
    lv_obj_set_y(s->wifi,warning?2:(HMI_VIEW_HEADER_HEIGHT-22)/2);
    lv_obj_set_y(s->mqtt,warning?-1:(HMI_VIEW_HEADER_HEIGHT-28)/2);
    show_when(s->age,warning);
    if(!warning)return;
    lv_obj_set_style_text_color(s->age,lv_color_hex(offline?0xFF5858:0xFFB547),0);
    if(offline)lv_label_set_text(s->age,"OFFLINE");
    else lv_label_set_text_fmt(s->age,"LAST %us",seconds);
}

void hmi_view_header_set_connectivity(hmi_view_header_connectivity_t *status, hmi_wifi_level_t level, bool mqtt)
{
    if (!status) return;
    if (status->wifi && status->level != level) {
        status->level = level;
        show_when(status->wifi, level != HMI_WIFI_HIDDEN);
        lv_obj_invalidate(status->wifi);
    }
    show_when(status->mqtt, mqtt);
}

lv_obj_t *hmi_view_header_create(lv_obj_t *view, const char *title, unsigned page,
                                 unsigned page_count, const hmi_view_header_actions_t *actions)
{
    const hmi_view_header_actions_t none = {0};
    if (!actions) actions = &none;
    lv_obj_t *header = lv_obj_create(view);
    lv_obj_remove_style_all(header);
    lv_obj_remove_flag(header, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(header, lv_pct(100), HMI_VIEW_HEADER_HEIGHT);
    lv_obj_set_style_bg_color(header, lv_color_hex(HEADER_BG), 0);
    lv_obj_set_style_bg_opa(header, LV_OPA_COVER, 0);
    header_button(header, LV_SYMBOL_LEFT, 0, TOUCH, actions->navigate, actions->previous);
    if (actions->page_names && actions->page_icons && page_count) {
        if (actions->connectivity) {
            /* Reserved left slots stay clear of the centred navigation at 3â€“6 pages. */
            lv_obj_t *wifi = lv_obj_create(header);
            lv_obj_remove_style_all(wifi);
            lv_obj_remove_flag(wifi, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_size(wifi, 26, 22);
            lv_obj_set_pos(wifi, 46, (HMI_VIEW_HEADER_HEIGHT - 22) / 2);
            lv_obj_add_flag(wifi, LV_OBJ_FLAG_HIDDEN);
            actions->connectivity->wifi = wifi;
            actions->connectivity->level = HMI_WIFI_HIDDEN;
            lv_obj_add_event_cb(wifi, draw_wifi, LV_EVENT_DRAW_MAIN, actions->connectivity);
            hmi_view_header_connectivity_t *s = actions->connectivity;
            s->mqtt = illustration(header, &mqttBadge);
            lv_obj_set_pos(s->mqtt, 75, (HMI_VIEW_HEADER_HEIGHT - 28) / 2);
            s->age = header_label(header, "", DIM, &hmi_roboto_12, TOUCH);
            s->age_seconds = 0;
            lv_obj_set_width(s->age, 58);
            lv_obj_set_y(s->age, 27);
            lv_obj_set_style_text_align(s->age, LV_TEXT_ALIGN_CENTER, 0);
            show_when(s->age, false);
            s->clock = header_label(header, "--:--", TEXT, &hmi_roboto_18, 102);
            s->utc_minute = -1;
            lv_obj_set_width(s->clock, 56);
            lv_obj_set_style_text_align(s->clock, LV_TEXT_ALIGN_CENTER, 0);
            hmi_view_header_set_connectivity(s, HMI_WIFI_HIDDEN, false);
        }
        const int32_t slot = 80;
        const int32_t start = (800 - slot * (int32_t)page_count) / 2;
        for (unsigned i = 0; i < page_count; ++i) {
            lv_obj_t *button = lv_button_create(header);
            lv_obj_remove_style_all(button);
            lv_obj_set_pos(button, start + slot * (int32_t)i, 0);
            lv_obj_set_size(button, slot, HMI_VIEW_HEADER_HEIGHT);
            lv_obj_set_style_bg_color(button, lv_color_hex(PRESSED), LV_STATE_PRESSED);
            lv_obj_set_style_bg_opa(button, LV_OPA_COVER, LV_STATE_PRESSED);
            const bool selected = i == page;
            const uint32_t color = actions->page_colors ? actions->page_colors[i]
                                                        : (selected ? TEXT : DIM);
            if (selected) {
                lv_obj_t *frame = lv_obj_create(button);
                lv_obj_remove_style_all(frame);
                lv_obj_remove_flag(frame, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_size(frame, slot - 14, HMI_VIEW_HEADER_HEIGHT - 4);
                lv_obj_center(frame);
                lv_obj_set_style_radius(frame, 6, 0);
                lv_obj_set_style_bg_color(frame, lv_color_hex(SELECTED_BG), 0);
                lv_obj_set_style_bg_opa(frame, LV_OPA_COVER, 0);
                lv_obj_set_style_border_color(frame, lv_color_hex(actions->page_colors ? color : SELECTED_BORDER), 0);
                lv_obj_set_style_border_width(frame, 1, 0);
            }
            lv_obj_t *icon = illustration(button, badges[actions->page_icons[i]]);
            if (!selected) lv_obj_set_style_image_opa(icon, LV_OPA_80, 0);
            lv_obj_align(icon, LV_ALIGN_TOP_MID, 0, 3);
            lv_obj_t *name = header_label(button, actions->page_names[i], selected ? TEXT : DIM,
                                          &caption_font, 0);
            lv_obj_align(name, LV_ALIGN_BOTTOM_MID, 0, -4);
            if (actions->select)
                lv_obj_add_event_cb(button, actions->select, LV_EVENT_CLICKED, (void *)(uintptr_t)i);
        }
    } else {
        header_label(header, title, TEXT, &lv_font_montserrat_20, 46);
    }
    lv_obj_t *mode = header_label(header, "AUTO", DIM, &hmi_roboto_12, 666);
    header_button(header, NULL, 728, TOUCH_NARROW, actions->settings, NULL);
    header_button(header, LV_SYMBOL_RIGHT, 764, TOUCH_NARROW, actions->navigate, actions->next);
    return mode;
}

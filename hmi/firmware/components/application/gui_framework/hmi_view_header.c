#include "hmi_view_header.h"
#include "hmi_panel_geometry.h"
#include <stdbool.h>

/* Geometry from the 800 x 480 reference artwork. Touch targets stay at
 * least 36 x 43 px although the glyphs are small. */
enum {
    HEADER_BG = 0x202B37, PRESSED = 0x344251, TEXT = 0xFFFFFF, DIM = 0xBAC8D6,
    /* Selected page: a frame a little lighter than the header. */
    SELECTED_BG = 0x2E3D4D, SELECTED_BORDER = 0x4A5D71,
    TOUCH = 44, TOUCH_NARROW = 36, ONLINE = 0x65D2A7
};
#include "dashboard_icons.inc"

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

void hmi_view_header_set_connectivity(hmi_view_header_connectivity_t *status, bool wifi, bool mqtt)
{
    if (!status) return;
    show_when(status->wifi, wifi);
    show_when(status->mqtt, wifi && mqtt);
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
            actions->connectivity->wifi = header_label(header, LV_SYMBOL_WIFI, ONLINE, &lv_font_montserrat_18, 52);
            actions->connectivity->mqtt = header_label(header, LV_SYMBOL_REFRESH " MQTT", ONLINE, &lv_font_montserrat_12, 80);
            hmi_view_header_set_connectivity(actions->connectivity, false, false);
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
                lv_obj_set_size(frame, slot - 6, HMI_VIEW_HEADER_HEIGHT - 2);
                lv_obj_center(frame);
                lv_obj_set_style_radius(frame, 6, 0);
                lv_obj_set_style_bg_color(frame, lv_color_hex(SELECTED_BG), 0);
                lv_obj_set_style_bg_opa(frame, LV_OPA_COVER, 0);
                lv_obj_set_style_border_color(frame, lv_color_hex(actions->page_colors ? color : SELECTED_BORDER), 0);
                lv_obj_set_style_border_width(frame, 1, 0);
            }
            lv_obj_t *icon = illustration(button, badges[actions->page_icons[i]]);
            if (!selected) lv_obj_set_style_image_opa(icon, LV_OPA_80, 0);
            lv_obj_align(icon, LV_ALIGN_TOP_MID, 0, 2);
            lv_obj_t *name = header_label(button, actions->page_names[i], selected ? TEXT : DIM,
                                          &lv_font_montserrat_10, 0);
            lv_obj_align(name, LV_ALIGN_BOTTOM_MID, 0, -3);
            if (actions->select)
                lv_obj_add_event_cb(button, actions->select, LV_EVENT_CLICKED, (void *)(uintptr_t)i);
        }
    } else {
        header_label(header, title, TEXT, &lv_font_montserrat_20, 46);
    }
    lv_obj_t *mode = header_label(header, "AUTO", DIM, &lv_font_montserrat_12, 662);
    header_button(header, NULL, 728, TOUCH_NARROW, actions->settings, NULL);
    header_button(header, LV_SYMBOL_RIGHT, 764, TOUCH_NARROW, actions->navigate, actions->next);
    return mode;
}

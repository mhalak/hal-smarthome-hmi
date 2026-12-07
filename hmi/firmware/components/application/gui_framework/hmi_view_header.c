#include "hmi_view_header.h"

/* Geometry from the 800 x 480 reference artwork. Touch targets stay at
 * least 36 x 43 px although the glyphs are small. */
enum {
    HEADER_BG = 0x202B37, PRESSED = 0x344251, TEXT = 0xFFFFFF, DIM = 0xBAC8D6,
    TOUCH = 44, TOUCH_NARROW = 36
};

static lv_obj_t *header_label(lv_obj_t *header, const char *text, uint32_t color,
                              const lv_font_t *font, int32_t x)
{
    lv_obj_t *item = lv_label_create(header);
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
    lv_obj_t *glyph = lv_label_create(button);
    lv_label_set_text(glyph, symbol);
    lv_obj_set_style_text_color(glyph, lv_color_hex(TEXT), 0);
    lv_obj_set_style_text_font(glyph, &lv_font_montserrat_20, 0);
    lv_obj_center(glyph);
    if (callback) lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, context);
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
    header_label(header, title, TEXT, &lv_font_montserrat_20, 46);
    lv_obj_t *mode = header_label(header, "AUTO", DIM, &lv_font_montserrat_12, 638);
    lv_obj_t *count = header_label(header, "", DIM, &lv_font_montserrat_12, 707);
    lv_label_set_text_fmt(count, "%u/%u", page + 1, page_count);
    header_button(header, LV_SYMBOL_SETTINGS, 728, TOUCH_NARROW, actions->settings, NULL);
    header_button(header, LV_SYMBOL_RIGHT, 764, TOUCH_NARROW, actions->navigate, actions->next);
    return mode;
}

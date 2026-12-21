#pragma once
#include "hmi_popup_model.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Static storage, one instance per owner. Widgets are reused across configurations. */
typedef struct {
    lv_obj_t *root, *line, *name, *value, *percent, *bar;
} hmi_popup_slot_t;

typedef struct {
    lv_obj_t *overlay, *title, *status, *alert, *body, *footer, *hint, *action;
    struct {
        lv_obj_t *button, *caption;
        void (*press)(void);
    } commands[HMI_POPUP_COMMANDS];
    hmi_popup_slot_t slots[HMI_POPUP_MAX_ROWS];
    void (*on_input)(void);
    void (*on_close)(void);
} hmi_popup_t;

/* LVGL thread only. Keep the instance alive until its screen is destroyed.
 * The title font and input hook are optional and must outlive the popup. */
void hmi_popup_create(hmi_popup_t *popup,lv_obj_t *parent,const lv_font_t *title_font,
                      void (*on_input)(void));
/* Copies visible text. Refreshing an open popup keeps its scroll position.
 * Close before switching to a different item. */
void hmi_popup_show(hmi_popup_t *popup,const hmi_popup_config_t *config);
void hmi_popup_close(hmi_popup_t *popup);
bool hmi_popup_visible(const hmi_popup_t *popup);

#ifdef __cplusplus
}
#endif

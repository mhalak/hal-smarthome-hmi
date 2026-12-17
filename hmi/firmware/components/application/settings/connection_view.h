#pragma once
#include "lvgl.h"

/* Both objects are borrowed for the lifetime of the settings screen. */
void connection_view_add_actions(lv_obj_t *actions, lv_obj_t *return_screen);
void connection_view_dismiss(void);

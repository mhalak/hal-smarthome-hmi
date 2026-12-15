#pragma once
#include <stdint.h>
#include "lvgl.h"

/* Rev 1.2 ruler calibration (#66). A pixel is wider than it is high.
 * Keep the framebuffer, hit areas and page layout in native coordinates. */
enum { HMI_ASPECT_Y = (480 * 256 + 224) / 448 };
static inline int32_t hmi_panel_height(int32_t px)
{
    return (px * HMI_ASPECT_Y + 128) / 256;
}

/* A glyph can change aspect independently of its button or flex cell. */
static inline void hmi_panel_glyph(lv_obj_t *label)
{
    lv_obj_set_style_transform_pivot_y(label,lv_pct(50),0);
    lv_obj_set_style_transform_scale_y(label,HMI_ASPECT_Y,0);
}

#pragma once
#include "lvgl.h"

/* LVGL's bundled Montserrat subset omits U+00B5. Draw just the micro sign
 * here and let Montserrat handle every other character in the label. */
static const uint8_t water_micro_bitmap[] = {
    0xdc,0x00,0x00,0x9e,
    0xdc,0x00,0x00,0x9e,
    0xdc,0x00,0x00,0x9e,
    0xdc,0x00,0x00,0x9e,
    0xdc,0x00,0x00,0x9e,
    0xde,0x00,0x00,0xce,
    0xdf,0xb3,0x29,0xfe,
    0xdc,0xaf,0xf9,0x8e,
    0xdc,0x00,0x00,0x00,
    0xdc,0x00,0x00,0x00,
    0xdc,0x00,0x00,0x00,
};
static const lv_font_fmt_txt_glyph_dsc_t water_micro_glyphs[] = {
    {0}, {.adv_w=160, .box_w=8, .box_h=11, .ofs_x=1, .ofs_y=-3}
};
static const lv_font_fmt_txt_cmap_t water_micro_map = {
    .range_start=0xB5, .range_length=1, .glyph_id_start=1,
    .type=LV_FONT_FMT_TXT_CMAP_FORMAT0_TINY
};
static const lv_font_fmt_txt_dsc_t water_micro_data = {
    .glyph_bitmap=water_micro_bitmap, .glyph_dsc=water_micro_glyphs,
    .cmaps=&water_micro_map, .cmap_num=1, .bpp=4
};
static const lv_font_t water_type_font = {
    .get_glyph_dsc=lv_font_get_glyph_dsc_fmt_txt,
    .get_glyph_bitmap=lv_font_get_bitmap_fmt_txt,
    .line_height=16, .base_line=3, .dsc=&water_micro_data,
    .fallback=&lv_font_montserrat_14
};
static const lv_font_t water_detail_font = {
    .get_glyph_dsc=lv_font_get_glyph_dsc_fmt_txt,
    .get_glyph_bitmap=lv_font_get_bitmap_fmt_txt,
    .line_height=18, .base_line=3, .dsc=&water_micro_data,
    .fallback=&lv_font_montserrat_16
};

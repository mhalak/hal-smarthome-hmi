#ifndef HMI_SPLIT_KEYBOARD_H
#define HMI_SPLIT_KEYBOARD_H
#include "lvgl.h"

/* One instance per screen; all operations run on the GUI task. */
typedef struct {
    lv_obj_t *row,*letters,*numbers,*field;
} hmi_split_keyboard_t;
void hmi_split_keyboard_create(hmi_split_keyboard_t *kb,lv_obj_t *parent,int32_t height);
void hmi_split_keyboard_show(hmi_split_keyboard_t *kb,lv_obj_t *field);
void hmi_split_keyboard_hide(hmi_split_keyboard_t *kb);
#endif

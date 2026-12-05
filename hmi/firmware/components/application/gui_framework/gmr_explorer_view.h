#ifndef HMI_GMR_EXPLORER_VIEW_H
#define HMI_GMR_EXPLORER_VIEW_H
#include "lvgl.h"
#include <stdbool.h>
#include <stdint.h>
void gmr_explorer_view_create(lv_obj_t *parent,bool (*clock)(uint64_t *));
void gmr_explorer_view_update(uint32_t tick);
void gmr_explorer_view_close_details(void);
#endif

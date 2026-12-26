#pragma once
#include "cabinet_widgets.h"

typedef enum { CAB_WAITING, CAB_OFF, CAB_ON } cab_indication_t;
void cabinet_power_indicate(uint16_t relay,cab_indication_t state);
void cabinet_power_clear(void);

/* The list owns navigation and selection. A null record denotes a group. */
void cabinet_power_draw(lv_obj_t *root,hmi_popup_t *popup,const cab_catalog_t *catalog,
                        const cab_display_data_t *data,const cab_record_t *record,
                        cab_scope_t scope,void (*filter)(cab_scope_t));

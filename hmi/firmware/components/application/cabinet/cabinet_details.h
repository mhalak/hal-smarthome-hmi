#pragma once
#include "cabinet_catalog.h"
#include "cabinet_view_model.h"
#include "hmi_popup.h"

/* One scratch configuration per Cabinet view. LVGL copies each string in show(). */
void cabinet_record_details(hmi_popup_t *popup,const cab_catalog_t *catalog,
                            const cab_record_t *record,cab_icon_t part,const cab_asset_live_t *meter,
                            bool simulated);
bool cabinet_relay_port_bound(void);
const cab_record_t *cabinet_popup_relay(const hmi_popup_t *popup);
void cabinet_asset_details(hmi_popup_t *popup,const cab_display_data_t *data,
                           const cab_asset_t *asset,const cab_branch_t *branch);
void cabinet_unknown_details(hmi_popup_t *popup,const char *label,const cab_branch_t *branch);

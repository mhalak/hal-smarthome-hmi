#pragma once
#include "hmi_settings_model.h"
typedef enum {
    HMI_STORE_LOADED,HMI_STORE_DEFAULTS,HMI_STORE_BAD_RECORD,HMI_STORE_UNAVAILABLE
} hmi_store_status_t;
hmi_store_status_t hmi_settings_load(hmi_settings_t *value);
bool hmi_settings_save(void *context,hmi_settings_t value);

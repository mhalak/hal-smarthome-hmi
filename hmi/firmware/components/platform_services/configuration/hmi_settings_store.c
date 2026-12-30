#include "hmi_settings_store.h"
#include "nvs.h"
#include "nvs_flash.h"
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif
#if CONFIG_HMI_DIAG_LOG_INTERVAL_S > 0
#include "hmi_timeline.h"
#endif

static bool initialized;
static const char *const ns="hmi_ui";
static const char *const key="navigation";

hmi_store_status_t hmi_settings_load(hmi_settings_t *value)
{
    /* Never erase NVS on failure: it may contain other subsystem settings. */
    initialized=nvs_flash_init()==ESP_OK;
    if(!initialized)return HMI_STORE_UNAVAILABLE;
    nvs_handle_t handle;
    esp_err_t err=nvs_open(ns,NVS_READONLY,&handle);
    if(err==ESP_ERR_NVS_NOT_FOUND)return HMI_STORE_DEFAULTS;
    if(err!=ESP_OK)return HMI_STORE_UNAVAILABLE;
    uint64_t raw;
    err=nvs_get_u64(handle,key,&raw);
    nvs_close(handle);
    if(err==ESP_ERR_NVS_NOT_FOUND)return HMI_STORE_DEFAULTS;
    if(err==ESP_ERR_NVS_TYPE_MISMATCH)return HMI_STORE_BAD_RECORD;
    if(err!=ESP_OK)return HMI_STORE_UNAVAILABLE;
    return hmi_settings_unpack(raw,value)?HMI_STORE_LOADED:HMI_STORE_BAD_RECORD;
}

bool hmi_settings_save(void *context,hmi_settings_t value)
{
    (void)context;
    if(!initialized || !hmi_settings_valid(value))return false;
    nvs_handle_t handle;
    if(nvs_open(ns,NVS_READWRITE,&handle)!=ESP_OK)return false;
#if CONFIG_HMI_DIAG_LOG_INTERVAL_S > 0
    const uint64_t start=hmi_timeline_begin();
#endif
    esp_err_t err=nvs_set_u64(handle,key,hmi_settings_pack(value));
    if(err==ESP_OK)err=nvs_commit(handle);
#if CONFIG_HMI_DIAG_LOG_INTERVAL_S > 0
    hmi_timeline_span(HMI_EVT_UI,start,sizeof(uint64_t),err==ESP_OK);
#endif
    nvs_close(handle);
    return err==ESP_OK;
}

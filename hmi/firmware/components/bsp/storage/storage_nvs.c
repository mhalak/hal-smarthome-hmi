#include "hmi_storage_port.h"
#include "nvs.h"
#include "nvs_flash.h"
#include <stdbool.h>
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif
#if CONFIG_HMI_DIAG_LOG_INTERVAL_S > 0
#include "hmi_timeline.h"
#endif

static hmi_storage_result_t map_read_error(esp_err_t err)
{
    if(err==ESP_ERR_NVS_NOT_FOUND)return HMI_STORAGE_NOT_FOUND;
    if(err==ESP_ERR_NVS_TYPE_MISMATCH)return HMI_STORAGE_BAD_RECORD;
    return HMI_STORAGE_UNAVAILABLE;
}
/* A dedicated partition. Only a partition that holds nothing but rebuildable
 * data may be erased when NVS cannot mount it (new layout, other old data). */
typedef struct { const char *label; bool erasable; } dedicated_partition_t;
static esp_err_t open_record(void *context,const char *ns,nvs_open_mode_t mode,nvs_handle_t *handle)
{
    /* Only the dedicated static providers have a non-null context. */
    if(context){
        const dedicated_partition_t *part=context;
        esp_err_t err=nvs_flash_init_partition(part->label);
        if(part->erasable&&(err==ESP_ERR_NVS_NO_FREE_PAGES||err==ESP_ERR_NVS_NEW_VERSION_FOUND)){
            if(nvs_flash_erase_partition(part->label)==ESP_OK)err=nvs_flash_init_partition(part->label);
        }
        if(err!=ESP_OK)return ESP_FAIL;
        return nvs_open_from_partition(part->label,ns,mode,handle);
    }
    esp_err_t err=nvs_flash_init();
    if(err!=ESP_OK)return ESP_FAIL;
    return nvs_open(ns,mode,handle);
}
static hmi_storage_result_t read_record(void *context,const char *ns,const char *key,
                                       uint8_t *out,size_t cap,size_t *written)
{
    /* Only the normal history provider can rebuild its own partition. */
    nvs_handle_t handle;
    esp_err_t err=open_record(context,ns,NVS_READONLY,&handle);
    if(err!=ESP_OK)return map_read_error(err);
    size_t n=0;
    err=nvs_get_blob(handle,key,NULL,&n);
    if(err!=ESP_OK){nvs_close(handle);return map_read_error(err);}
    if(!n||n>HMI_STORAGE_MAX_RECORD_BYTES){nvs_close(handle);return HMI_STORAGE_BAD_RECORD;}
    if(cap<n){nvs_close(handle);*written=n;return HMI_STORAGE_BUFFER_TOO_SMALL;}
    if(!out){nvs_close(handle);return HMI_STORAGE_BAD_ARGUMENT;}
    size_t actual=cap;
    err=nvs_get_blob(handle,key,out,&actual);
    nvs_close(handle);
    if(err==ESP_ERR_NVS_INVALID_LENGTH){*written=actual;return HMI_STORAGE_BUFFER_TOO_SMALL;}
    if(err!=ESP_OK)return err==ESP_ERR_NVS_NOT_FOUND?HMI_STORAGE_UNAVAILABLE:map_read_error(err);
    *written=actual;
    return HMI_STORAGE_OK;
}
static hmi_storage_result_t commit_record(void *context,const char *ns,const char *key,
                                         const uint8_t *data,size_t size)
{
    nvs_handle_t handle;
    if(open_record(context,ns,NVS_READWRITE,&handle)!=ESP_OK)return HMI_STORAGE_UNAVAILABLE;
#if CONFIG_HMI_DIAG_LOG_INTERVAL_S > 0
    const uint64_t start=hmi_timeline_begin();
#endif
    esp_err_t err=nvs_set_blob(handle,key,data,size);
    if(err==ESP_OK)err=nvs_commit(handle);
#if CONFIG_HMI_DIAG_LOG_INTERVAL_S > 0
    const dedicated_partition_t *part=context;
    const hmi_event_kind_t kind=!part?HMI_EVT_RECORD:part->erasable?HMI_EVT_HISTORY:HMI_EVT_CONFIG;
    hmi_timeline_span(kind,start,size,err==ESP_OK);
#endif
    nvs_close(handle);
    /* Once a write was attempted, do not claim rollback on an error. */
    return err==ESP_OK?HMI_STORAGE_OK:HMI_STORAGE_COMMIT_UNKNOWN;
}
const hmi_storage_port_t *hmi_storage_nvs(void)
{
    static const hmi_storage_port_t p={NULL,read_record,commit_record};
    return &p;
}
const hmi_storage_port_t *hmi_storage_comm_nvs(void)
{
    static const dedicated_partition_t part={"comm_cfg",false};
    static const hmi_storage_port_t p={(void *)&part,read_record,commit_record};
    return &p;
}
const hmi_storage_port_t *hmi_storage_history_nvs(void)
{
    static const dedicated_partition_t part={"history",true};
    static const hmi_storage_port_t p={(void *)&part,read_record,commit_record};
    return &p;
}
const hmi_storage_port_t *hmi_storage_history_probe_nvs(void)
{
    static const dedicated_partition_t part={"history",false};
    static const hmi_storage_port_t p={(void *)&part,read_record,NULL};
    return &p;
}

#include "hmi_storage_port.h"
#include "nvs.h"
#include "nvs_flash.h"

static hmi_storage_result_t map_read_error(esp_err_t err)
{
    if(err==ESP_ERR_NVS_NOT_FOUND)return HMI_STORAGE_NOT_FOUND;
    if(err==ESP_ERR_NVS_TYPE_MISMATCH)return HMI_STORAGE_BAD_RECORD;
    return HMI_STORAGE_UNAVAILABLE;
}
static hmi_storage_result_t read_record(void *context,const char *ns,const char *key,
                                       uint8_t *out,size_t cap,size_t *written)
{
    (void)context;
    /* Never erase or reformat storage; it contains unrelated settings. */
    if(nvs_flash_init()!=ESP_OK)return HMI_STORAGE_UNAVAILABLE;
    nvs_handle_t handle;
    esp_err_t err=nvs_open(ns,NVS_READONLY,&handle);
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
    if(err!=ESP_OK)return map_read_error(err);
    *written=actual;
    return HMI_STORAGE_OK;
}
static hmi_storage_result_t commit_record(void *context,const char *ns,const char *key,
                                         const uint8_t *data,size_t size)
{
    (void)context;
    if(nvs_flash_init()!=ESP_OK)return HMI_STORAGE_UNAVAILABLE;
    nvs_handle_t handle;
    if(nvs_open(ns,NVS_READWRITE,&handle)!=ESP_OK)return HMI_STORAGE_UNAVAILABLE;
    esp_err_t err=nvs_set_blob(handle,key,data,size);
    if(err==ESP_OK)err=nvs_commit(handle);
    nvs_close(handle);
    /* Once a write was attempted, do not claim rollback on an error. */
    return err==ESP_OK?HMI_STORAGE_OK:HMI_STORAGE_COMMIT_UNKNOWN;
}
const hmi_storage_port_t *hmi_storage_nvs(void)
{
    static const hmi_storage_port_t p={NULL,read_record,commit_record};
    return &p;
}

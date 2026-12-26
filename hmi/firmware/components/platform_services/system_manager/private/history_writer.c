#include "history_writer.h"
#include "hmi_storage_port.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <string.h>

/* One saved record; its size is fixed by the energy application (about 21 KB). */
enum { HISTORY_RECORD_CAP=24*1024 };
static const char *const NS="energy",*const KEY="chart";

static SemaphoreHandle_t lock;
static TaskHandle_t task;
static uint8_t *staged,*writing;         /* PSRAM; staged is guarded by lock */
static size_t staged_size;
static bool staged_dirty;
static product_history_load_t loaded=PRODUCT_HISTORY_PENDING;

static void writer(void *arg)
{
    (void)arg;
    size_t n=0;
    hmi_storage_result_t r=hmi_storage_read(hmi_storage_history_nvs(),NS,KEY,writing,HISTORY_RECORD_CAP,&n);
    /* A transient boot failure must not look like an empty chart. Keep
     * sampling in RAM with load pending. Only this worker waits, with no
     * mutex or NVS handle held. Never repeat a partition erase on retry. */
    for(unsigned retry=0;r==HMI_STORAGE_UNAVAILABLE && retry<2;retry++){
        vTaskDelay(pdMS_TO_TICKS(retry?4000:1000));
        r=hmi_storage_read(hmi_storage_history_probe_nvs(),NS,KEY,writing,HISTORY_RECORD_CAP,&n);
    }
    xSemaphoreTake(lock,portMAX_DELAY);
    if(r==HMI_STORAGE_OK&&!staged_dirty){
        memcpy(staged,writing,n);
        staged_size=n;
    }
    loaded=r==HMI_STORAGE_OK?PRODUCT_HISTORY_LOADED:PRODUCT_HISTORY_NONE;
    xSemaphoreGive(lock);
    if(r!=HMI_STORAGE_OK&&r!=HMI_STORAGE_NOT_FOUND)ESP_LOGW("history","Saved chart unreadable: %d",(int)r);
    for(;;){
        ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
        xSemaphoreTake(lock,portMAX_DELAY);
        const bool dirty=staged_dirty;
        const size_t size=staged_size;
        if(dirty)memcpy(writing,staged,size);
        staged_dirty=false;
        xSemaphoreGive(lock);
        if(!dirty)continue;
        const hmi_storage_result_t w=hmi_storage_commit(hmi_storage_history_nvs(),NS,KEY,writing,size);
        if(w==HMI_STORAGE_COMMIT_UNKNOWN)ESP_LOGW("history","Chart save unconfirmed");
        else if(w!=HMI_STORAGE_OK)ESP_LOGW("history","Chart save failed: %d",(int)w);
        else ESP_LOGI("history","Chart history committed (%u bytes)",(unsigned)size);
    }
}

static product_history_load_t load(void *context,uint8_t *out,size_t cap,size_t *size)
{
    (void)context;
    if(!lock)return PRODUCT_HISTORY_NONE;
    product_history_load_t result=PRODUCT_HISTORY_PENDING;
    if(xSemaphoreTake(lock,0)!=pdTRUE)return result;     /* busy: ask again next time */
    result=loaded;
    if(result==PRODUCT_HISTORY_LOADED){
        if(out&&size&&staged_size&&staged_size<=cap){
            memcpy(out,staged,staged_size);
            *size=staged_size;
        }else result=PRODUCT_HISTORY_NONE;
    }
    xSemaphoreGive(lock);
    return result;
}

static void save(void *context,const uint8_t *data,size_t size)
{
    (void)context;
    if(!lock||!data||!size||size>HISTORY_RECORD_CAP)return;
    if(xSemaphoreTake(lock,0)!=pdTRUE)return;            /* skipped; the next save follows */
    memcpy(staged,data,size);
    staged_size=size;
    staged_dirty=true;
    xSemaphoreGive(lock);
    xTaskNotifyGive(task);
}

static product_energy_history_port_t port={NULL,NULL,load,save};

const product_energy_history_port_t *history_writer_start(bool (*utc_ms)(void *context,int64_t *out))
{
    port.utc_ms=utc_ms;
    if(lock)return &port;
    staged=heap_caps_malloc(HISTORY_RECORD_CAP,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    writing=heap_caps_malloc(HISTORY_RECORD_CAP,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    SemaphoreHandle_t m=xSemaphoreCreateMutex();
    /* The task uses the lock at once. Internal stack: flash writes run with
     * the cache disabled. */
    lock=m;
    if(staged&&writing&&m&&xTaskCreate(writer,"hmi_history",4096,NULL,tskIDLE_PRIORITY+1,&task)==pdPASS)
        return &port;
    ESP_LOGW("history","Chart history will not be saved: no memory for the writer");
    lock=NULL;
    if(m)vSemaphoreDelete(m);
    heap_caps_free(staged);
    heap_caps_free(writing);
    staged=writing=NULL;
    return &port;
}

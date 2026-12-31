"""Test named NVS routing with a fake ESP-IDF API, without flash access."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

BSP = Path(__file__).resolve().parents[2] / "firmware/components/bsp/storage"


class LiveConfigNvsTests(unittest.TestCase):
    def test_partition_isolation(self):
        build_and_run(NVS_HEADER, PARTITION_TEST, trace=True)
        build_and_run(NVS_HEADER, HISTORY_TEST)

    def test_history_boot_recovery(self):
        build_and_run(NVS_HEADER, WRITER_TEST, writer=True)


NVS_HEADER = r"""
#include <stddef.h>
typedef int esp_err_t;
typedef int nvs_handle_t;
typedef enum { NVS_READONLY, NVS_READWRITE } nvs_open_mode_t;
enum { ESP_OK, ESP_FAIL, ESP_ERR_NVS_NOT_FOUND, ESP_ERR_NVS_TYPE_MISMATCH,
    ESP_ERR_NVS_INVALID_LENGTH, ESP_ERR_NVS_NO_FREE_PAGES, ESP_ERR_NVS_NEW_VERSION_FOUND };
esp_err_t nvs_flash_init(void);
esp_err_t nvs_flash_init_partition(const char *);
esp_err_t nvs_flash_erase_partition(const char *);
esp_err_t nvs_open(const char *,nvs_open_mode_t,nvs_handle_t *);
esp_err_t nvs_open_from_partition(const char *,const char *,nvs_open_mode_t,nvs_handle_t *);
esp_err_t nvs_get_blob(nvs_handle_t,const char *,void *,size_t *);
esp_err_t nvs_set_blob(nvs_handle_t,const char *,const void *,size_t);
esp_err_t nvs_commit(nvs_handle_t);
void nvs_close(nvs_handle_t);
"""
PARTITION_TEST = r"""
#include "hmi_timeline.h"
#include "nvs.h"
#include "hmi_storage_port.h"
#include <assert.h>
#include <string.h>
static unsigned defaults, dedicated, closes;
static unsigned traces;
uint64_t hmi_timeline_begin(void){return 1234;}
void hmi_timeline_span(hmi_event_kind_t kind,uint64_t start,uint32_t bytes,uint32_t ok){
    assert(kind==HMI_EVT_CONFIG && start==1234 && bytes==2);
    assert(ok==(traces==0));
    traces++;
}
static esp_err_t init_status, open_status, probe_status, read_status, write_status, commit_status;
static int last;
esp_err_t nvs_flash_init(void){defaults++;return init_status;}
esp_err_t nvs_flash_init_partition(const char *p){assert(!strcmp(p,"comm_cfg"));dedicated++;return init_status;}
/* Communication settings are never erased, even when NVS cannot mount them. */
esp_err_t nvs_flash_erase_partition(const char *p){(void)p;assert(0);return ESP_FAIL;}
esp_err_t nvs_open(const char *ns,nvs_open_mode_t mode,nvs_handle_t *h){
    (void)mode;assert(!strcmp(ns,"comm"));*h=last=1;return open_status;
}
esp_err_t nvs_open_from_partition(const char *p,const char *ns,nvs_open_mode_t mode,nvs_handle_t *h){
    (void)mode;assert(!strcmp(p,"comm_cfg")&&!strcmp(ns,"comm"));*h=last=2;return open_status;
}
esp_err_t nvs_get_blob(nvs_handle_t h,const char *key,void *out,size_t *n){
    assert(h==last&&!strcmp(key,"live_config"));
    if(!out){*n=2;return probe_status;}
    if(read_status==ESP_OK){memcpy(out,"hi",2);*n=2;}return read_status;
}
esp_err_t nvs_set_blob(nvs_handle_t h,const char *key,const void *data,size_t size){
    assert(h==last&&!strcmp(key,"live_config")&&size==2&&!memcmp(data,"hi",2));return write_status;
}
esp_err_t nvs_commit(nvs_handle_t h){assert(h==last);return commit_status;}
void nvs_close(nvs_handle_t h){assert(h==last);closes++;}
int main(void){
    const hmi_storage_port_t *p=hmi_storage_comm_nvs();
    uint8_t buf[2];size_t n;
    assert(hmi_storage_read(p,"comm","live_config",buf,2,&n)==HMI_STORAGE_OK&&n==2&&!memcmp(buf,"hi",2));
    assert(hmi_storage_commit(p,"comm","live_config",buf,2)==HMI_STORAGE_OK);
    assert(!defaults&&dedicated==2&&closes==2);
    init_status=ESP_ERR_NVS_NOT_FOUND;
    assert(hmi_storage_read(p,"comm","live_config",buf,2,&n)==HMI_STORAGE_UNAVAILABLE);
    init_status=ESP_ERR_NVS_NO_FREE_PAGES;
    assert(hmi_storage_commit(p,"comm","live_config",buf,2)==HMI_STORAGE_UNAVAILABLE);
    init_status=ESP_ERR_NVS_NEW_VERSION_FOUND;
    assert(hmi_storage_read(p,"comm","live_config",buf,2,&n)==HMI_STORAGE_UNAVAILABLE);
    init_status=ESP_ERR_NVS_NOT_FOUND;
    assert(hmi_storage_commit(p,"comm","live_config",buf,2)==HMI_STORAGE_UNAVAILABLE);
    init_status=ESP_OK;open_status=ESP_ERR_NVS_NOT_FOUND;
    assert(hmi_storage_read(p,"comm","live_config",buf,2,&n)==HMI_STORAGE_NOT_FOUND);
    open_status=ESP_OK;probe_status=ESP_ERR_NVS_TYPE_MISMATCH;
    assert(hmi_storage_read(p,"comm","live_config",buf,2,&n)==HMI_STORAGE_BAD_RECORD);
    probe_status=ESP_ERR_NVS_NOT_FOUND;
    assert(hmi_storage_read(p,"comm","live_config",buf,2,&n)==HMI_STORAGE_NOT_FOUND);
    probe_status=ESP_OK;
    assert(hmi_storage_read(p,"comm","live_config",buf,1,&n)==HMI_STORAGE_BUFFER_TOO_SMALL);
    read_status=ESP_ERR_NVS_NOT_FOUND;
    assert(hmi_storage_read(p,"comm","live_config",buf,2,&n)==HMI_STORAGE_UNAVAILABLE);
    read_status=ESP_OK;write_status=ESP_FAIL;
    assert(hmi_storage_commit(p,"comm","live_config",buf,2)==HMI_STORAGE_COMMIT_UNKNOWN);
    write_status=ESP_OK;commit_status=ESP_FAIL;
    assert(hmi_storage_commit(p,"comm","live_config",buf,2)==HMI_STORAGE_COMMIT_UNKNOWN);
    assert(!defaults);
    p=hmi_storage_nvs();
    assert(hmi_storage_read(p,"comm","live_config",buf,2,&n)==HMI_STORAGE_OK&&defaults==1&&last==1);
    assert(traces==3); /* one success, one failed set, one failed commit */
}
"""


HISTORY_TEST = r"""
#include "nvs.h"
#include "hmi_storage_port.h"
#include <assert.h>
#include <string.h>
static unsigned defaults, inits, erases;
static esp_err_t first_init, erase_status;
esp_err_t nvs_flash_init(void){defaults++;return ESP_OK;}
esp_err_t nvs_flash_init_partition(const char *p){
    assert(!strcmp(p,"history"));
    return inits++==0?first_init:ESP_OK;
}
esp_err_t nvs_flash_erase_partition(const char *p){assert(!strcmp(p,"history"));erases++;return erase_status;}
esp_err_t nvs_open(const char *ns,nvs_open_mode_t mode,nvs_handle_t *h){(void)ns;(void)mode;(void)h;assert(0);return ESP_FAIL;}
esp_err_t nvs_open_from_partition(const char *p,const char *ns,nvs_open_mode_t mode,nvs_handle_t *h){
    (void)mode;assert(!strcmp(p,"history")&&!strcmp(ns,"energy"));*h=3;return ESP_OK;
}
esp_err_t nvs_get_blob(nvs_handle_t h,const char *key,void *out,size_t *n){
    assert(h==3&&!strcmp(key,"chart"));(void)out;(void)n;return ESP_ERR_NVS_NOT_FOUND;
}
esp_err_t nvs_set_blob(nvs_handle_t h,const char *key,const void *data,size_t size){
    assert(h==3&&!strcmp(key,"chart"));(void)data;(void)size;return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t h){assert(h==3);return ESP_OK;}
void nvs_close(nvs_handle_t h){assert(h==3);}
static void reset(esp_err_t init,esp_err_t erase){inits=erases=0;first_init=init;erase_status=erase;}
int main(void){
    const hmi_storage_port_t *p=hmi_storage_history_nvs();
    uint8_t buf[2]={1,2};size_t n;
    /* Mounts on its own partition, never the settings NVS. */
    reset(ESP_OK,ESP_OK);
    assert(hmi_storage_read(p,"energy","chart",buf,2,&n)==HMI_STORAGE_NOT_FOUND&&!erases&&inits==1);
    /* Rebuildable chart data: a partition NVS cannot mount is erased once and used. */
    reset(ESP_ERR_NVS_NO_FREE_PAGES,ESP_OK);
    assert(hmi_storage_commit(p,"energy","chart",buf,2)==HMI_STORAGE_OK&&erases==1&&inits==2);
    reset(ESP_ERR_NVS_NEW_VERSION_FOUND,ESP_OK);
    assert(hmi_storage_read(p,"energy","chart",buf,2,&n)==HMI_STORAGE_NOT_FOUND&&erases==1);
    /* A failed erase leaves it unavailable; other mount errors never erase. */
    reset(ESP_ERR_NVS_NO_FREE_PAGES,ESP_FAIL);
    assert(hmi_storage_commit(p,"energy","chart",buf,2)==HMI_STORAGE_UNAVAILABLE&&erases==1&&inits==1);
    reset(ESP_FAIL,ESP_OK);
    assert(hmi_storage_read(p,"energy","chart",buf,2,&n)==HMI_STORAGE_UNAVAILABLE&&!erases);
    assert(!defaults);
}
"""


# Run the actual startup task. Mode 6 continues through a save after a
# transient boot failure. No lock or handle may survive a delay.
WRITER_TEST = r"""
#include "history_writer.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
static void (*worker)(void *);
static const product_energy_history_port_t *port;
static int locked, mode, mounts, delays, erases, handles, reads;
static int notified, writes, commits, pauses;
int xTaskCreate(void (*entry)(void *),const char *name,int stack,void *arg,int priority,TaskHandle_t *out){
    (void)name;(void)stack;(void)arg;(void)priority;
    worker=entry;*out=1;return pdPASS;
}
SemaphoreHandle_t xSemaphoreCreateMutex(void){return &locked;}
void vSemaphoreDelete(SemaphoreHandle_t m){(void)m;assert(0);}
int xSemaphoreTake(SemaphoreHandle_t m,unsigned wait){
    assert(m==&locked&&!locked&&(wait==0||wait==portMAX_DELAY));
    locked=1;return pdTRUE;
}
int xSemaphoreGive(SemaphoreHandle_t m){assert(m==&locked&&locked);locked=0;return pdTRUE;}
void xTaskNotifyGive(TaskHandle_t task){assert(mode==6&&task==1&&!locked);notified++;}
void vTaskDelay(unsigned ticks){
    if(notified){
        assert(!locked&&!handles&&commits==1&&ticks>=30);
        pauses++;
        return;
    }
    uint8_t out[4];size_t n=0;
    assert(!locked&&!handles&&++delays<=2);
    assert(ticks==(delays==1?1000u:4000u));
    assert(port->load(NULL,out,sizeof out,&n)==PRODUCT_HISTORY_PENDING&&!n);
}
unsigned ulTaskNotifyTake(int clear,unsigned wait){
    assert(clear&&wait==portMAX_DELAY&&!locked&&!handles);
    uint8_t out[4];size_t n=0;
    const product_history_load_t status=port->load(NULL,out,sizeof out,&n);
    if(mode==6){
        assert(status==PRODUCT_HISTORY_NONE&&delays==2&&!erases);
        if(!notified){
            uint8_t bytes[4]={1,2,3,4};
            port->save(NULL,bytes,sizeof bytes);
            memset(bytes,0,sizeof bytes);
            assert(notified==1);
            return 1;
        }
        assert(reads==4&&writes==2&&commits==2&&pauses==1);
        exit(0);
    }
    if(mode<=2)assert(status==PRODUCT_HISTORY_LOADED&&n==4&&!memcmp(out,"good",4));
    else assert(status==PRODUCT_HISTORY_NONE&&!n);
    const int expected=mode<=2?mode:(mode==4?0:2);
    const int legacy_attempts=1+expected;
    const int index_probes=mode<=2||mode==4;
    assert(delays==expected&&mounts==legacy_attempts+index_probes);
    assert(reads==(mode==5?0:legacy_attempts));
    assert(!erases);exit(0);
}
esp_err_t nvs_flash_init(void){assert(0);return ESP_FAIL;}
esp_err_t nvs_flash_init_partition(const char *p){
    assert(!strcmp(p,"history")&&++mounts<=(mode==6?8:4));
    if(mode==5)return mounts==1?ESP_FAIL:ESP_ERR_NVS_NEW_VERSION_FOUND;
    return ESP_OK;
}
esp_err_t nvs_flash_erase_partition(const char *p){(void)p;erases++;return ESP_FAIL;}
esp_err_t nvs_open(const char *ns,nvs_open_mode_t m,nvs_handle_t *h){
    (void)ns;(void)m;(void)h;assert(0);return ESP_FAIL;
}
esp_err_t nvs_open_from_partition(const char *p,const char *ns,nvs_open_mode_t m,nvs_handle_t *h){
    assert(!strcmp(p,"history")&&!strcmp(ns,"energy")&&!handles&&!locked);
    assert(m==NVS_READONLY||(mode==6&&notified&&m==NVS_READWRITE));
    *h=++handles;return ESP_OK;
}
esp_err_t nvs_get_blob(nvs_handle_t h,const char *key,void *out,size_t *n){
    if(!strcmp(key,"chart_idx")){
        assert(!out&&h==1&&handles==1&&(mode<=2||mode==4||mode==6));
        return ESP_ERR_NVS_NOT_FOUND;
    }
    assert(h==1&&handles==1&&!strcmp(key,"chart"));
    if(!out){reads++;*n=4;return mode==4?ESP_ERR_NVS_NOT_FOUND:ESP_OK;}
    assert(*n>=4);*n=4;
    if(reads<=(mode==6?3:mode)){memcpy(out,"part",4);return ESP_FAIL;}
    memcpy(out,"good",4);return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t h,const char *key,const void *data,size_t size){
    assert(mode==6&&notified&&h==1&&handles==1&&!locked&&reads==4);
    if(!writes)assert(!strcmp(key,"b00")&&size==4&&!memcmp(data,"\1\2\3\4",4));
    else assert(!strcmp(key,"chart_idx")&&size==32&&pauses==1);
    writes++;
    return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t h){assert(mode==6&&h==1&&writes>commits);commits++;return ESP_OK;}
void nvs_close(nvs_handle_t h){assert(h==1&&handles==1);handles--;}
int main(int argc,char **argv){
    assert(argc==2);mode=atoi(argv[1]);
    port=history_writer_start(NULL);
    assert(port&&worker);worker(NULL);return 1;
}
"""

RTOS = r"""
#pragma once
#define pdTRUE 1
#define pdPASS 1
#define tskIDLE_PRIORITY 0
#define portMAX_DELAY 0x7fffffffu
#define pdMS_TO_TICKS(t) (t)
typedef void *SemaphoreHandle_t;
typedef int TaskHandle_t;
int xTaskCreate(void (*)(void *),const char *,int,void *,int,TaskHandle_t *);
SemaphoreHandle_t xSemaphoreCreateMutex(void);
void vSemaphoreDelete(SemaphoreHandle_t);
int xSemaphoreTake(SemaphoreHandle_t,unsigned);
int xSemaphoreGive(SemaphoreHandle_t);
void vTaskDelay(unsigned);
void xTaskNotifyGive(TaskHandle_t);
unsigned ulTaskNotifyTake(int,unsigned);
"""


def writer_inputs(root):
    (root / "freertos").mkdir()
    (root / "freertos/FreeRTOS.h").write_text(RTOS)
    for name in ("semphr.h", "task.h"):
        (root / "freertos" / name).write_text('#include "FreeRTOS.h"\n')
    (root / "esp_heap_caps.h").write_text(
        "#include <stdlib.h>\n#define heap_caps_malloc(n,c) malloc(n)\n#define heap_caps_free(p) free(p)\n")
    (root / "esp_log.h").write_text("#define ESP_LOGW(...) ((void)0)\n#define ESP_LOGI(...) ((void)0)\n")
    components = BSP.parents[1]
    manager = components / "platform_services/system_manager/private"
    return ["-I", str(manager), "-I", str(components / "application/gui_framework"),
            str(manager / "history_writer.c")]


def build_and_run(header, test, writer=False, trace=False):
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        (root / "nvs.h").write_text(header)
        (root / "nvs_flash.h").write_text("")
        src, exe = root / "test.c", root / "test"
        src.write_text(test)
        subprocess.run(shlex.split(os.environ.get("CC", "cc")) +
            ["-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic",
             "-I", str(root), "-I", str(BSP), str(src), str(BSP / "storage_port.c"),
             *(["-DCONFIG_HMI_DIAG_LOG_INTERVAL_S=10", "-I",
                str(BSP.parents[1] / "platform_services/logger/include")] if trace else []),
             str(BSP / "storage_nvs.c"), *(writer_inputs(root) if writer else []),
             "-o", str(exe)], check=True)
        for args in ([(str(mode),) for mode in range(7)] if writer else [()]):
            subprocess.run([str(exe), *args], check=True, timeout=10)

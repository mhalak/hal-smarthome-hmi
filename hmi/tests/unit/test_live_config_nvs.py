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
        header = r"""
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
        test = r"""
#include "nvs.h"
#include "hmi_storage_port.h"
#include <assert.h>
#include <string.h>
static unsigned defaults, dedicated, closes;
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
}
"""
        build_and_run(header, test)
        build_and_run(header, HISTORY_TEST)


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


def build_and_run(header, test):
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        (root / "nvs.h").write_text(header)
        (root / "nvs_flash.h").write_text("")
        src, exe = root / "test.c", root / "test"
        src.write_text(test)
        subprocess.run(shlex.split(os.environ.get("CC", "cc")) +
            ["-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic",
             "-I", str(root), "-I", str(BSP), str(src), str(BSP / "storage_port.c"),
             str(BSP / "storage_nvs.c"), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)

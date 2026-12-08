"""Versioned live configuration: validation, persistence and failure reconciliation."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2] / "firmware/components"
CFG = ROOT / "platform_services/configuration"
BSP = ROOT / "bsp/storage"


class LiveConfigTests(unittest.TestCase):
    def test_record(self):
        source = r"""
#include "hmi_live_config.h"
#include <assert.h>
#include <string.h>

typedef struct {
    hmi_live_config_t data;
    size_t size;
    unsigned writes;
    int mode;
} fake_t;

static hmi_storage_result_t read_blob(void *ctx, const char *ns, const char *key,
    uint8_t *out, size_t cap, size_t *size)
{
    fake_t *f = ctx;
    assert(!strcmp(ns,"comm") && !strcmp(key,"live_config"));
    if (f->mode == 3) return HMI_STORAGE_UNAVAILABLE;
    if (!f->size) return HMI_STORAGE_NOT_FOUND;
    *size = f->size;
    if (cap < f->size) return HMI_STORAGE_BUFFER_TOO_SMALL;
    memcpy(out,&f->data,f->size);
    return HMI_STORAGE_OK;
}
static hmi_storage_result_t write_blob(void *ctx, const char *ns, const char *key,
    const uint8_t *data, size_t size)
{
    fake_t *f = ctx;
    assert(!strcmp(ns,"comm") && !strcmp(key,"live_config"));
    f->writes++;
    if (f->mode != 1) {
        memcpy(&f->data,data,size); f->size = size;
        if (f->mode == 2) f->data.version[0] = 'X';
    }
    return HMI_STORAGE_COMMIT_UNKNOWN;
}
static hmi_live_config_t valid(void)
{
    hmi_live_config_t c = {0};
    memcpy(c.version,"HLC2",4);
    strcpy(c.hb_ms,"30000");
    strcpy(c.wifi_ssid,"Example WiFi");
    strcpy(c.wifi_pass,"example-pass");
    strcpy(c.mqtt_uri,"mqtts://broker.example:8883");
    strcpy(c.mqtt_user,"user");
    strcpy(c.mqtt_pass,"pass");
    strcpy(c.t_hb,"example/hb");
    strcpy(c.t0,"example/pv");
    strcpy(c.t1,"example/grid");
    strcpy(c.t2,"example/house");
    return c;
}
int main(void)
{
    fake_t f = {0};
    hmi_storage_port_t p = {&f,read_blob,write_blob};
    hmi_live_config_t a = valid(), b = a, out = {0};
    char buf[128];
    assert(hmi_live_config_valid(&a));
    char host[128], port[6];
    bool tls = false;
    assert(hmi_live_broker_uri_split(a.mqtt_uri,host,sizeof host,port,&tls));
    assert(tls && !strcmp(host,"broker.example") && !strcmp(port,"8883"));
    assert(hmi_live_broker_uri_split("mqtt://192.168.1.25",host,sizeof host,port,&tls));
    assert(!tls && !strcmp(port,"1883"));
    assert(hmi_live_broker_uri_build(buf,sizeof buf,host,port,tls));
    assert(!strcmp(buf,"mqtt://192.168.1.25:1883"));
    assert(!hmi_live_broker_uri_build(buf,sizeof buf,host,"65536",tls));
    assert(!hmi_live_broker_uri_build(buf,sizeof buf,"host:1883","1883",tls));
    b=a; b.mqtt_user[0]=b.mqtt_pass[0]=b.t_hb[0]=b.t0[0]=b.t1[0]=b.t2[0]=0;
    assert(hmi_live_config_valid(&b));
    assert(hmi_live_config_get(&b,"t0",buf,sizeof buf)==HMI_LIVE_VALUE_ABSENT);
    strcpy(b.t1,"example/grid"); assert(hmi_live_config_valid(&b));   /* heartbeat topic is optional */
    strcpy(b.t_hb,"example/hb"); assert(hmi_live_config_valid(&b));
    strcpy(b.t_hb,"example/grid"); assert(!hmi_live_config_valid(&b)); /* topics stay distinct */
    strcpy(b.t_hb,"example/hb");
    b=a; strcpy(b.mqtt_uri,"mqtt://host");
    strcpy(b.mqtt_cid,"Client_01"); assert(hmi_live_config_valid(&b));
    assert(hmi_live_config_get(&b,"mqtt_cid",buf,sizeof buf)==HMI_LIVE_VALUE_OK && !strcmp(buf,"Client_01"));
    assert(hmi_live_config_get(&b,NULL,buf,sizeof buf)==HMI_LIVE_VALUE_ERROR);
    b=a;
    assert(hmi_live_config_get(&a,"transport",buf,sizeof buf)==HMI_LIVE_VALUE_OK && !strcmp(buf,"mqtt"));
    assert(hmi_live_config_get(&a,"mqtt_cid",buf,sizeof buf)==HMI_LIVE_VALUE_ABSENT);
    assert(hmi_live_config_get(&a,"mqtt_prefix",buf,sizeof buf)==HMI_LIVE_VALUE_ABSENT);
    assert(hmi_live_config_get(&a,"wifi_pass",buf,2)==HMI_LIVE_VALUE_ERROR);
    assert(hmi_live_config_get(&a,"wifi_ssid",buf,sizeof buf)==HMI_LIVE_VALUE_OK && !strcmp(buf,a.wifi_ssid));
    assert(hmi_live_config_load(&p,&out)==HMI_LIVE_CONFIG_ABSENT);
    assert(hmi_live_config_save(&p,NULL,&a)==HMI_RECORD_NEW && f.writes==1);
    assert(hmi_live_config_load(&p,&out)==HMI_LIVE_CONFIG_LOADED && !memcmp(&out,&a,sizeof a));
    assert(hmi_live_config_save(&p,&a,&a)==HMI_RECORD_NEW && f.writes==1);
    strcpy(b.hb_ms,"1000");
    f.mode=1;
    assert(hmi_live_config_save(&p,&a,&b)==HMI_RECORD_OLD && f.writes==2);
    f.mode=0;
    assert(hmi_live_config_save(&p,&a,&b)==HMI_RECORD_NEW && f.writes==3);
    assert(hmi_live_config_save(&p,&a,&a)==HMI_RECORD_RECOVERY_REQUIRED && f.writes==3);
    f.mode=2;
    assert(hmi_live_config_save(&p,&b,&a)==HMI_RECORD_RECOVERY_REQUIRED && f.writes==4);
    assert(hmi_live_config_load(&p,&out)==HMI_LIVE_CONFIG_FAILED);
    assert(hmi_live_config_save(&p,NULL,&a)==HMI_RECORD_RECOVERY_REQUIRED && f.writes==4);
    f.mode=3;
    assert(hmi_live_config_load(&p,&out)==HMI_LIVE_CONFIG_FAILED);
    f.mode=0; f.size=sizeof(a);
    f.data=a; f.data.mqtt_pass[sizeof f.data.mqtt_pass-1]='x';
    assert(hmi_live_config_load(&p,&out)==HMI_LIVE_CONFIG_FAILED);
    f.size=sizeof(a)-1;
    assert(hmi_live_config_load(&p,&out)==HMI_LIVE_CONFIG_FAILED);
    b=a; strcpy(b.t2,b.t1); assert(!hmi_live_config_valid(&b));
    b=a; strcpy(b.t2,"bad/#"); assert(!hmi_live_config_valid(&b));
    b=a; strcpy(b.mqtt_uri,"mqtt://user:pass@host"); assert(!hmi_live_config_valid(&b));
    b=a; strcpy(b.mqtt_uri,"mqtt://host:0"); assert(!hmi_live_config_valid(&b));
    b=a; strcpy(b.mqtt_uri,"mqtt://host:65536"); assert(!hmi_live_config_valid(&b));
    b=a; strcpy(b.mqtt_uri,"https://host"); assert(!hmi_live_config_valid(&b));
    b=a; strcpy(b.mqtt_uri,"mqtts://"); assert(!hmi_live_config_valid(&b));
    b=a; strcpy(b.hb_ms,"999"); assert(!hmi_live_config_valid(&b));
    b=a; strcpy(b.hb_ms,"600001"); assert(!hmi_live_config_valid(&b));
    b=a; strcpy(b.hb_ms,"-1000"); assert(!hmi_live_config_valid(&b));
    b=a; memset(b.wifi_ssid,'x',sizeof b.wifi_ssid); assert(!hmi_live_config_valid(&b));
    b=a; strcpy(b.wifi_pass,"short"); assert(!hmi_live_config_valid(&b));
    b=a; b.mqtt_user[0]=0; assert(!hmi_live_config_valid(&b));
    b=a; strcpy(b.mqtt_cid,"invalid/id"); assert(!hmi_live_config_valid(&b));
    b=a; b.mqtt_user[0]='\n'; assert(!hmi_live_config_valid(&b));
    assert(hmi_live_config_save(&p,NULL,&b)==HMI_RECORD_BAD_ARGUMENT && f.writes==4);

    /* Phase topics t3..t8: optional, distinct from every other topic, readable by key. */
    b=a; strcpy(b.t3,"example/l1_current"); strcpy(b.t8,"example/l3_power");
    assert(hmi_live_config_valid(&b));
    assert(hmi_live_config_get(&b,"t3",buf,sizeof buf)==HMI_LIVE_VALUE_OK && !strcmp(buf,"example/l1_current"));
    assert(hmi_live_config_get(&b,"t8",buf,sizeof buf)==HMI_LIVE_VALUE_OK && !strcmp(buf,"example/l3_power"));
    assert(hmi_live_config_get(&b,"t5",buf,sizeof buf)==HMI_LIVE_VALUE_ABSENT);
    strcpy(b.t5,"example/l1_current"); assert(!hmi_live_config_valid(&b));
    strcpy(b.t5,"example/grid"); assert(!hmi_live_config_valid(&b));
    strcpy(b.t5,"example/+"); assert(!hmi_live_config_valid(&b));
    b.t5[0]=0; assert(hmi_live_config_valid(&b));
    b=a; memcpy(b.version,"HLC1",4); assert(!hmi_live_config_valid(&b));

    /* A stored V1 record (HLC1, 781 bytes) loads with empty phase topics. */
    assert(sizeof a==1357 && HMI_LIVE_CONFIG_V1_SIZE==781);
    f.mode=0; f.writes=0;
    memset(&f.data,0,sizeof f.data);
    memcpy(&f.data,&a,HMI_LIVE_CONFIG_V1_SIZE); memcpy(f.data.version,"HLC1",4);
    f.size=HMI_LIVE_CONFIG_V1_SIZE;
    assert(hmi_live_config_load(&p,&out)==HMI_LIVE_CONFIG_LOADED && !memcmp(&out,&a,sizeof a));
    /* Bytes past the V1 size never count for a V1 record, and other sizes fail. */
    f.size=HMI_LIVE_CONFIG_V1_SIZE+1;
    assert(hmi_live_config_load(&p,&out)==HMI_LIVE_CONFIG_FAILED);
    f.size=sizeof a;   /* HLC1 tag with the V2 size */
    assert(hmi_live_config_load(&p,&out)==HMI_LIVE_CONFIG_FAILED);
    f.size=HMI_LIVE_CONFIG_V1_SIZE;
    /* Saving over the stored V1 record replaces it with V2 (one write). */
    b=a; strcpy(b.t3,"example/l1_current");
    assert(hmi_live_config_save(&p,&a,&b)==HMI_RECORD_NEW && f.writes==1);
    assert(f.size==sizeof b && !memcmp(f.data.version,"HLC2",4));
    assert(hmi_live_config_load(&p,&out)==HMI_LIVE_CONFIG_LOADED && !memcmp(&out,&b,sizeof b));
    /* A V1 record that differs from the expected one is not overwritten. */
    memset(&f.data,0,sizeof f.data);
    memcpy(&f.data,&a,HMI_LIVE_CONFIG_V1_SIZE); memcpy(f.data.version,"HLC1",4);
    strcpy(f.data.hb_ms,"2000"); f.size=HMI_LIVE_CONFIG_V1_SIZE;
    assert(hmi_live_config_save(&p,&a,&b)==HMI_RECORD_RECOVERY_REQUIRED && f.writes==1);

    /* Upgrade helper: either version, nothing else. */
    hmi_live_config_t up;
    uint8_t v1[HMI_LIVE_CONFIG_V1_SIZE];
    memcpy(v1,&a,sizeof v1); memcpy(v1,"HLC1",4);
    assert(hmi_live_config_upgrade(v1,sizeof v1,&up) && !memcmp(&up,&a,sizeof a));
    assert(hmi_live_config_upgrade(&b,sizeof b,&up) && !memcmp(&up,&b,sizeof b));
    assert(!hmi_live_config_upgrade(v1,sizeof v1-1,&up) && !hmi_live_config_upgrade(&a,sizeof a-1,&up));
    memcpy(v1,"HLC2",4); assert(!hmi_live_config_upgrade(v1,sizeof v1,&up));
    assert(!hmi_live_config_upgrade(NULL,sizeof a,&up) && !hmi_live_config_upgrade(&a,sizeof a,NULL));
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "test.c"
            exe = Path(tmp) / "test"
            src.write_text(source)
            cc = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run(cc + ["-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic",
                "-I", str(BSP), "-I", str(CFG), str(src), str(BSP / "storage_port.c"),
                str(CFG / "hmi_record_store.c"), str(CFG / "hmi_live_config.c"),
                "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)

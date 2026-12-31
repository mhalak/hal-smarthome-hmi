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
    union { hmi_live_config_t data; uint8_t raw[HMI_LIVE_CONFIG_V2_SIZE]; } u;   /* older records are larger */
    size_t size;
    unsigned writes;
    int mode;
    bool link;
} fake_t;

static hmi_storage_result_t read_blob(void *ctx, const char *ns, const char *key,
    uint8_t *out, size_t cap, size_t *size)
{
    fake_t *f = ctx;
    assert(!strcmp(ns,"comm") && !strcmp(key,f->link?"live_link":"live_config"));
    if (f->mode == 3) return HMI_STORAGE_UNAVAILABLE;
    if (!f->size) return HMI_STORAGE_NOT_FOUND;
    *size = f->size;
    if (cap < f->size) return HMI_STORAGE_BUFFER_TOO_SMALL;
    memcpy(out,&f->u.data,f->size);
    return HMI_STORAGE_OK;
}
static hmi_storage_result_t write_blob(void *ctx, const char *ns, const char *key,
    const uint8_t *data, size_t size)
{
    fake_t *f = ctx;
    assert(!strcmp(ns,"comm") && !strcmp(key,f->link?"live_link":"live_config"));
    f->writes++;
    if (f->mode != 1) {
        memcpy(&f->u.data,data,size); f->size = size;
        if (f->mode == 2) f->u.data.version[0] = 'X';
    }
    return HMI_STORAGE_COMMIT_UNKNOWN;
}
static hmi_live_config_t valid(void)
{
    hmi_live_config_t c = {0};
    memcpy(c.version,"HLC3",4);
    strcpy(c.hb_ms,"30000");
    strcpy(c.wifi_ssid,"Example WiFi");
    strcpy(c.wifi_pass,"example-pass");
    strcpy(c.mqtt_uri,"mqtts://broker.example:8883");
    strcpy(c.mqtt_user,"user");
    strcpy(c.mqtt_pass,"pass");
    strcpy(c.t_energy,"example/energy");
    return c;
}
/* A stored V1 (HLC1) or V2 (HLC2) record: the common fields of `a`, then per-signal topics. */
static size_t legacy(uint8_t *out,const hmi_live_config_t *a,int version)
{
    const size_t size=version==1?HMI_LIVE_CONFIG_V1_SIZE:HMI_LIVE_CONFIG_V2_SIZE;
    memset(out,0,size);
    memcpy(out,a,HMI_LIVE_CONFIG_COMMON_SIZE);
    memcpy(out,version==1?"HLC1":"HLC2",4);
    const char *topics[]={"example/hb","example/pv","example/grid","example/house","example/l1a"};
    for(size_t i=0;i<(version==1?4u:5u);i++)strcpy((char *)out+HMI_LIVE_CONFIG_COMMON_SIZE+96*i,topics[i]);
    return size;
}
int main(void)
{
    fake_t f = {0};
    hmi_storage_port_t p = {&f,read_blob,write_blob};
    hmi_live_config_t a = valid(), b = a, out = {0};
    char buf[128];
    fake_t link={.link=true};
    hmi_storage_port_t lp={&link,read_blob,write_blob};
    hmi_live_link_t next,prev;
    assert(hmi_live_link_load(&lp,&next)==HMI_LIVE_CONFIG_ABSENT && !next.rtu);
    next.rtu=1;
    assert(hmi_live_link_save(&lp,NULL,&next)==HMI_RECORD_BAD_ARGUMENT && !link.writes);
    next.slave=248;
    assert(hmi_live_link_save(&lp,NULL,&next)==HMI_RECORD_BAD_ARGUMENT && !link.writes);
    next.slave=17; next.baud=4; next.parity=1;
    assert(hmi_live_link_save(&lp,NULL,&next)==HMI_RECORD_NEW);
    assert(hmi_live_link_load(&lp,&prev)==HMI_LIVE_CONFIG_LOADED && prev.rtu);
    assert(hmi_live_link_get(&prev,"transport",buf,sizeof buf)==HMI_LIVE_VALUE_OK && !strcmp(buf,"modbus_rtu"));
    assert(hmi_live_link_get(&prev,"rtu_base",buf,sizeof buf)==HMI_LIVE_VALUE_OK && !strcmp(buf,"1000"));
    assert(hmi_live_link_get(&prev,"rtu_slave",buf,sizeof buf)==HMI_LIVE_VALUE_OK && !strcmp(buf,"17"));
    assert(hmi_live_link_get(&prev,"rtu_par",buf,sizeof buf)==HMI_LIVE_VALUE_OK && !strcmp(buf,"even"));
    assert(hmi_live_link_get(&prev,"rtu_baud",buf,sizeof buf)==HMI_LIVE_VALUE_OK && !strcmp(buf,"19200"));
    const uint8_t old_link[8]={'H','T','R','1',1,17,4,1};
    assert(link.size==sizeof old_link && !memcmp(link.u.raw,old_link,sizeof old_link));
    assert(hmi_live_link_get(&prev,"rtu_energy_v",buf,sizeof buf)==HMI_LIVE_VALUE_OK && !strcmp(buf,"1"));
    next.energy_version=3;
    assert(hmi_live_link_save(&lp,&prev,&next)==HMI_RECORD_BAD_ARGUMENT && link.writes==1);
    next.energy_version=2;
    assert(hmi_live_link_save(&lp,&prev,&next)==HMI_RECORD_NEW);
    assert(link.size==8 && !memcmp(link.u.raw,"HTR2",4) && !memcmp(link.u.raw+4,old_link+4,4));
    assert(hmi_live_link_load(&lp,&prev)==HMI_LIVE_CONFIG_LOADED);
    assert(hmi_live_link_get(&prev,"rtu_energy_v",buf,sizeof buf)==HMI_LIVE_VALUE_OK && !strcmp(buf,"2"));
    assert(hmi_live_link_get(&prev,"rtu_energy_v",buf,1)==HMI_LIVE_VALUE_ERROR);
    next.energy_version=1;
    assert(hmi_live_link_save(&lp,&prev,&next)==HMI_RECORD_NEW);
    assert(!memcmp(link.u.raw,old_link,sizeof old_link));
    link.size=7;
    assert(hmi_live_link_load(&lp,&prev)==HMI_LIVE_CONFIG_FAILED);
    link.size=8;
    link.u.raw[3]='3';
    assert(hmi_live_link_load(&lp,&prev)==HMI_LIVE_CONFIG_FAILED);
    link.u.raw[3]='1';
    assert(hmi_live_link_load(&lp,&prev)==HMI_LIVE_CONFIG_LOADED);
    assert(hmi_live_link_get(&prev,"wifi_pass",buf,sizeof buf)==HMI_LIVE_VALUE_ABSENT);
    assert(hmi_live_link_get(&prev,"rtu_slave",buf,2)==HMI_LIVE_VALUE_ERROR);
    next.rtu=0; link.mode=1;
    assert(hmi_live_link_save(&lp,&prev,&next)==HMI_RECORD_OLD);
    link.mode=0;
    assert(hmi_live_link_save(&lp,&prev,&next)==HMI_RECORD_NEW);
    assert(hmi_live_link_load(&lp,&prev)==HMI_LIVE_CONFIG_LOADED && !prev.rtu && prev.slave==17);
    assert(hmi_live_link_get(&prev,"transport",buf,sizeof buf)==HMI_LIVE_VALUE_OK && !strcmp(buf,"mqtt"));
    assert(hmi_live_link_get(&prev,"rtu_energy_v",buf,sizeof buf)==HMI_LIVE_VALUE_ABSENT);
    link.u.raw[0]='X';
    assert(hmi_live_link_load(&lp,&prev)==HMI_LIVE_CONFIG_FAILED);
    link.mode=3;
    assert(hmi_live_link_load(&lp,&prev)==HMI_LIVE_CONFIG_FAILED);
    assert(!f.writes);
    assert(hmi_live_config_valid(&a));
    char host[128], port[6];
    bool tls = false;
    assert(hmi_live_broker_uri_split(a.mqtt_uri,host,sizeof host,port,&tls));
    assert(tls && !strcmp(host,"broker.example") && !strcmp(port,"8883"));
    assert(hmi_live_broker_uri_split("mqtt://192.168.1.25",host,sizeof host,port,&tls));
    assert(!tls && !strcmp(port,"1883"));
    assert(!hmi_live_broker_port_valid(NULL));
    assert(!hmi_live_broker_port_valid(""));
    assert(!hmi_live_broker_port_valid("0"));
    assert(hmi_live_broker_port_valid("1"));
    assert(hmi_live_broker_port_valid("00001"));
    assert(hmi_live_broker_port_valid("65535"));
    assert(!hmi_live_broker_port_valid("65536"));
    assert(!hmi_live_broker_port_valid("000001"));
    assert(!hmi_live_broker_port_valid("12a"));
    assert(hmi_live_broker_uri_build(buf,sizeof buf,host,port,tls));
    assert(!strcmp(buf,"mqtt://192.168.1.25:1883"));
    assert(!hmi_live_broker_uri_build(buf,sizeof buf,host,"65536",tls));
    assert(!hmi_live_broker_uri_build(buf,sizeof buf,"host:1883","1883",tls));
    b=a; b.mqtt_user[0]=b.mqtt_pass[0]=b.t_energy[0]=0;
    assert(hmi_live_config_valid(&b));                                  /* the topic is optional: no data yet */
    assert(hmi_live_config_get(&b,"t_energy",buf,sizeof buf)==HMI_LIVE_VALUE_ABSENT);
    assert(hmi_live_config_get(&a,"t_energy",buf,sizeof buf)==HMI_LIVE_VALUE_OK && !strcmp(buf,"example/energy"));
    /* The old per-signal and heartbeat keys are gone: one topic only (#104). */
    assert(hmi_live_config_get(&a,"t_hb",buf,sizeof buf)==HMI_LIVE_VALUE_ABSENT);
    assert(hmi_live_config_get(&a,"t0",buf,sizeof buf)==HMI_LIVE_VALUE_ABSENT);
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
    f.u.data=a; f.u.data.mqtt_pass[sizeof f.u.data.mqtt_pass-1]='x';
    assert(hmi_live_config_load(&p,&out)==HMI_LIVE_CONFIG_FAILED);
    f.size=sizeof(a)-1;
    assert(hmi_live_config_load(&p,&out)==HMI_LIVE_CONFIG_FAILED);
    b=a; strcpy(b.t_energy,"bad/#"); assert(!hmi_live_config_valid(&b));
    b=a; strcpy(b.t_energy,"bad/+/x"); assert(!hmi_live_config_valid(&b));
    b=a; strcpy(b.t_energy,"has space"); assert(!hmi_live_config_valid(&b));
    b=a; memset(b.t_energy,'x',sizeof b.t_energy); assert(!hmi_live_config_valid(&b));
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

    b=a; memcpy(b.version,"HLC2",4); assert(!hmi_live_config_valid(&b));

    /* Stored V1 and V2 records load with their connection settings and no topic: their per-signal
     * topics do not exist any more, so the energy topic must be entered once. */
    assert(sizeof a==493 && HMI_LIVE_CONFIG_V1_SIZE==781 && HMI_LIVE_CONFIG_V2_SIZE==1357);
    static uint8_t raw[HMI_LIVE_CONFIG_V2_SIZE];
    hmi_live_config_t common=a; memset(common.t_energy,0,sizeof common.t_energy);
    for(int version=1;version<=2;version++){
        f.mode=0; f.writes=0;
        f.size=legacy(raw,&a,version); memcpy(&f.u.data,raw,f.size);
        assert(hmi_live_config_load(&p,&out)==HMI_LIVE_CONFIG_LOADED && !memcmp(&out,&common,sizeof out));
        /* Other sizes with that tag fail. */
        const size_t size=f.size;
        f.size=size+1; assert(hmi_live_config_load(&p,&out)==HMI_LIVE_CONFIG_FAILED);
        f.size=size-1; assert(hmi_live_config_load(&p,&out)==HMI_LIVE_CONFIG_FAILED);
        f.size=sizeof a; assert(hmi_live_config_load(&p,&out)==HMI_LIVE_CONFIG_FAILED);
        f.size=size;
        /* Saving over the stored legacy record replaces it with V3 (one write). */
        assert(hmi_live_config_save(&p,&common,&a)==HMI_RECORD_NEW && f.writes==1);
        assert(f.size==sizeof a && !memcmp(f.u.data.version,"HLC3",4));
        assert(hmi_live_config_load(&p,&out)==HMI_LIVE_CONFIG_LOADED && !memcmp(&out,&a,sizeof a));
        /* A legacy record that differs from the expected one is not overwritten. */
        f.size=legacy(raw,&a,version); raw[4]='2'; memcpy(&f.u.data,raw,f.size);   /* hb_ms "20000" */
        assert(hmi_live_config_save(&p,&common,&a)==HMI_RECORD_RECOVERY_REQUIRED && f.writes==1);
    }

    /* Upgrade helper: any of the three versions, nothing else. */
    hmi_live_config_t up;
    size_t n=legacy(raw,&a,1);
    assert(hmi_live_config_upgrade(raw,n,&up) && !memcmp(&up,&common,sizeof up));
    n=legacy(raw,&a,2);
    assert(hmi_live_config_upgrade(raw,n,&up) && !memcmp(&up,&common,sizeof up));
    assert(hmi_live_config_upgrade(&a,sizeof a,&up) && !memcmp(&up,&a,sizeof a));
    assert(!hmi_live_config_upgrade(raw,n-1,&up) && !hmi_live_config_upgrade(&a,sizeof a-1,&up));
    memcpy(raw,"HLC1",4); assert(!hmi_live_config_upgrade(raw,n,&up));
    memcpy(raw,"HLC3",4); assert(!hmi_live_config_upgrade(raw,n,&up));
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

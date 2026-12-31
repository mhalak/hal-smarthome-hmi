#include "hmi_live_editor.h"
#include <string.h>
#include <stdatomic.h>

typedef struct { size_t offset,capacity; bool secret; } field_t;
#define F(name,secret) {offsetof(hmi_live_config_t,name),sizeof(((hmi_live_config_t *)0)->name),secret}
static const field_t fields[HMI_LIVE_FIELD_COUNT]={
    F(wifi_ssid,false),F(wifi_pass,true),F(mqtt_uri,false),F(mqtt_user,false),
    F(mqtt_pass,true),F(mqtt_cid,false),F(hb_ms,false),F(t_energy,false)
};
#undef F
static const hmi_storage_port_t *storage;
static hmi_live_config_t original,draft;
static bool open,had_record,had_pending;
static bool rtu_available;
static _Atomic(hmi_live_scan_fn) scan_networks;
static _Atomic(hmi_live_test_fn) test_connection;
static char wifi_baseline[sizeof draft.wifi_pass],mqtt_baseline[sizeof draft.mqtt_pass];
static char wifi_baseline_ssid[sizeof draft.wifi_ssid],mqtt_baseline_user[sizeof draft.mqtt_user];
static void set_wifi_baseline(void)
{
    memcpy(wifi_baseline,draft.wifi_pass,sizeof wifi_baseline);
    memcpy(wifi_baseline_ssid,draft.wifi_ssid,sizeof wifi_baseline_ssid);
}
static void set_mqtt_baseline(void)
{
    memcpy(mqtt_baseline,draft.mqtt_pass,sizeof mqtt_baseline);
    memcpy(mqtt_baseline_user,draft.mqtt_user,sizeof mqtt_baseline_user);
}

static void wipe(void *v,size_t n)
{
    volatile unsigned char *p=v;
    while(n--)*p++=0;
}
void hmi_live_editor_cancel(void)
{
    wipe(&original,sizeof original);
    wipe(&draft,sizeof draft);
    wipe(wifi_baseline,sizeof wifi_baseline);
    wipe(mqtt_baseline,sizeof mqtt_baseline);
    wipe(wifi_baseline_ssid,sizeof wifi_baseline_ssid);
    wipe(mqtt_baseline_user,sizeof mqtt_baseline_user);
    open=false;had_record=false;had_pending=false;
}
void hmi_live_editor_bind(const hmi_storage_port_t *port)
{
    hmi_live_editor_cancel();
    storage=port;
}
hmi_live_config_status_t hmi_live_editor_begin(void)
{
    hmi_live_editor_cancel();
    if(!storage)return HMI_LIVE_CONFIG_FAILED;
    const hmi_live_config_status_t result=hmi_live_config_load(storage,&original);
    if(result==HMI_LIVE_CONFIG_FAILED)return result;
    had_record=result==HMI_LIVE_CONFIG_LOADED;
    if(!had_record){
        const hmi_live_config_status_t pending=hmi_live_config_load_pending(storage,&original);
        if(pending==HMI_LIVE_CONFIG_FAILED)return pending;
        had_pending=pending==HMI_LIVE_CONFIG_LOADED;
    }
    if(had_record||had_pending)draft=original;
    else {
        memcpy(draft.version,"HLC3",4);
        memcpy(draft.hb_ms,"30000",6);
    }
    set_wifi_baseline();
    set_mqtt_baseline();
    open=true;
    return had_pending?HMI_LIVE_CONFIG_LOADED:result;
}
size_t hmi_live_editor_limit(hmi_live_field_t field)
{
    return (unsigned)field<HMI_LIVE_FIELD_COUNT?fields[field].capacity-1:0;
}
bool hmi_live_editor_has_secret(hmi_live_field_t field)
{
    return open&&(unsigned)field<HMI_LIVE_FIELD_COUNT&&fields[field].secret&&
           *((const char *)&draft+fields[field].offset)!=0;
}
const char *hmi_live_editor_text(hmi_live_field_t field)
{
    if(!open||(unsigned)field>=HMI_LIVE_FIELD_COUNT||fields[field].secret)return "";
    return (const char *)&draft+fields[field].offset;
}
bool hmi_live_editor_set(hmi_live_field_t field,const char *text)
{
    if(!open||(unsigned)field>=HMI_LIVE_FIELD_COUNT||!text)return false;
    const field_t f=fields[field];
    size_t n=0;
    while(n<f.capacity&&text[n]){
        if((unsigned char)text[n]<32||(unsigned char)text[n]>126)return false;
        n++;
    }
    if(n==f.capacity)return false;
    char *dest=(char *)&draft+f.offset;
    if(f.secret&&!n&&(field==HMI_LIVE_WIFI_PASS?
       !strcmp(draft.wifi_ssid,wifi_baseline_ssid):!strcmp(draft.mqtt_user,mqtt_baseline_user))){
        memcpy(dest,field==HMI_LIVE_WIFI_PASS?wifi_baseline:mqtt_baseline,f.capacity);
    }else{
        memset(dest,0,f.capacity);
        memcpy(dest,text,n);
    }
    return true;
}
static uint32_t frame_crc(const uint8_t *data,size_t size)
{
    uint32_t crc=UINT32_MAX;
    for(size_t i=0;i<size;i++){
        crc^=data[i];
        for(unsigned bit=0;bit<8;bit++)
            crc=(crc>>1)^((crc&1)?UINT32_C(0xedb88320):0);
    }
    return crc^UINT32_MAX;
}
bool hmi_live_editor_stage_import(const uint8_t *frame,size_t size)
{
    if(!open||!frame||(size!=HMI_LIVE_IMPORT_SIZE&&size!=HMI_LIVE_IMPORT_V1_SIZE&&size!=HMI_LIVE_IMPORT_V2_SIZE)||
       memcmp(frame,"HIM1",4))return false;
    const uint8_t *tail=frame+size-4;
    const uint32_t expected=(uint32_t)tail[0]|((uint32_t)tail[1]<<8)|
        ((uint32_t)tail[2]<<16)|((uint32_t)tail[3]<<24);
    if(frame_crc(frame,size-4)!=expected)return false;
    hmi_live_config_t candidate;
    bool valid=hmi_live_config_upgrade(frame+4,size-8,&candidate)&&hmi_live_config_valid(&candidate);
    /* Canonical zero padding is obligatory, even with a valid checksum. */
    if(valid)for(size_t i=0;i<HMI_LIVE_FIELD_COUNT;i++){
        const field_t f=fields[i];
        const char *value=(const char *)&candidate+f.offset;
        for(size_t n=strlen(value)+1;n<f.capacity;n++)
            if(value[n])valid=false;
    }
    if(valid){
        draft=candidate;
        set_wifi_baseline();
        set_mqtt_baseline();
    }
    wipe(&candidate,sizeof candidate);
    return valid;
}
hmi_live_edit_result_t hmi_live_editor_apply(void)
{
    if(!open)return HMI_LIVE_EDIT_RECOVERY;
    if(!hmi_live_config_valid(&draft))return HMI_LIVE_EDIT_INVALID;
    const hmi_record_outcome_t result=hmi_live_config_save(storage,had_record?&original:NULL,&draft);
    if(result==HMI_RECORD_OLD)return HMI_LIVE_EDIT_RETRY;
    hmi_live_editor_cancel();
    return result==HMI_RECORD_NEW?HMI_LIVE_EDIT_SAVED:HMI_LIVE_EDIT_RECOVERY;
}


bool hmi_live_editor_saved(bool wifi)
{
    return open && (wifi?hmi_live_config_wifi_valid(&original):hmi_live_config_mqtt_valid(&original));
}

static hmi_live_edit_result_t apply_group(hmi_live_edit_group_t group,bool combined)
{
    if(!open)return HMI_LIVE_EDIT_RECOVERY;
    const bool wifi=group==HMI_LIVE_EDIT_WIFI;
    const bool sensors=group==HMI_LIVE_EDIT_SENSORS;
    hmi_live_config_t candidate=original;
    if(!had_record&&!had_pending){
        memcpy(candidate.version,"HLC3",4);
        memcpy(candidate.hb_ms,"30000",6);
    }
    const unsigned start=wifi?HMI_LIVE_WIFI_SSID:sensors?HMI_LIVE_HEARTBEAT_MS:HMI_LIVE_MQTT_URI;
    const unsigned end=wifi?HMI_LIVE_MQTT_URI:sensors||combined?HMI_LIVE_FIELD_COUNT:HMI_LIVE_HEARTBEAT_MS;
    for(unsigned i=start;i<end;i++){
        const field_t f=fields[i];
        memcpy((char *)&candidate+f.offset,(const char *)&draft+f.offset,f.capacity);
    }
    hmi_live_edit_result_t outcome=HMI_LIVE_EDIT_INVALID;
    const bool group_valid=wifi?hmi_live_config_wifi_valid(&candidate):
        sensors?hmi_live_config_sensors_valid(&candidate):hmi_live_config_mqtt_valid(&candidate);
    if(group_valid&&hmi_live_config_sensors_valid(&candidate)){
        const bool complete=hmi_live_config_valid(&candidate);
        const hmi_record_outcome_t result=complete?
            hmi_live_config_save(storage,had_record?&original:NULL,&candidate):
            hmi_live_config_save_pending(storage,had_pending?&original:NULL,&candidate);
        if(result==HMI_RECORD_NEW){
            original=candidate;
            had_record=complete;
            had_pending=!complete;
            if(wifi)set_wifi_baseline();
            else if(!sensors)set_mqtt_baseline();
            outcome=HMI_LIVE_EDIT_SAVED;
        }else if(result==HMI_RECORD_OLD)outcome=HMI_LIVE_EDIT_RETRY;
        else{
            hmi_live_editor_cancel();
            outcome=HMI_LIVE_EDIT_RECOVERY;
        }
    }
    wipe(&candidate,sizeof candidate);
    return outcome;
}

hmi_live_edit_result_t hmi_live_editor_apply_section(bool wifi)
{
    return apply_group(wifi?HMI_LIVE_EDIT_WIFI:HMI_LIVE_EDIT_MQTT,!wifi);
}

hmi_live_edit_result_t hmi_live_editor_apply_group(hmi_live_edit_group_t group)
{
    if((unsigned)group>HMI_LIVE_EDIT_SENSORS)return HMI_LIVE_EDIT_INVALID;
    return apply_group(group,false);
}

hmi_live_config_status_t hmi_live_editor_link(hmi_live_link_t *link)
{
    return open?hmi_live_link_load(storage,link):HMI_LIVE_CONFIG_FAILED;
}
void hmi_live_editor_bind_rtu(bool available){rtu_available=available;}
bool hmi_live_editor_rtu_available(void){return rtu_available;}

hmi_record_outcome_t hmi_live_editor_apply_link(const hmi_live_link_t *previous,const hmi_live_link_t *next)
{
    if(!open || !next || (next->rtu && !rtu_available))return HMI_RECORD_BAD_ARGUMENT;
    return hmi_live_link_save(storage,previous,next);
}

void hmi_live_editor_bind_scanner(hmi_live_scan_fn scanner)
{
    atomic_store(&scan_networks,scanner);
}

int hmi_live_editor_scan(bool start,char (*ssids)[33],size_t capacity)
{
    const hmi_live_scan_fn scanner=atomic_load(&scan_networks);
    return scanner?scanner(start,ssids,capacity):-1;
}

void hmi_live_editor_bind_test(hmi_live_test_fn test)
{
    atomic_store(&test_connection,test);
}

hmi_live_test_result_t hmi_live_editor_test(hmi_live_test_t connection)
{
    const hmi_live_test_fn test=atomic_load(&test_connection);
    return test?test(connection):HMI_TEST_UNAVAILABLE;
}

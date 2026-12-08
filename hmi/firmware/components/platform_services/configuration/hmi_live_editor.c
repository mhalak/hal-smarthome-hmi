#include "hmi_live_editor.h"
#include <string.h>

typedef struct { size_t offset,capacity; bool secret; } field_t;
#define F(name,secret) {offsetof(hmi_live_config_t,name),sizeof(((hmi_live_config_t *)0)->name),secret}
static const field_t fields[HMI_LIVE_FIELD_COUNT]={
    F(wifi_ssid,false),F(wifi_pass,true),F(mqtt_uri,false),F(mqtt_user,false),
    F(mqtt_pass,true),F(mqtt_cid,false),F(hb_ms,false),F(t_hb,false),
    F(t0,false),F(t1,false),F(t2,false)
};
#undef F
static const hmi_storage_port_t *storage;
static hmi_live_config_t original,draft;
static bool open,had_record;
static char wifi_baseline[sizeof draft.wifi_pass],mqtt_baseline[sizeof draft.mqtt_pass];
static void set_secret_baseline(void)
{
    memcpy(wifi_baseline,draft.wifi_pass,sizeof wifi_baseline);
    memcpy(mqtt_baseline,draft.mqtt_pass,sizeof mqtt_baseline);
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
    open=false;had_record=false;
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
    if(had_record)draft=original;
    else {
        memcpy(draft.version,"HLC1",4);
        memcpy(draft.hb_ms,"30000",6);
    }
    set_secret_baseline();
    open=true;
    return result;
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
    if(f.secret&&!n){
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
    if(!open||!frame||size!=HMI_LIVE_IMPORT_SIZE||memcmp(frame,"HIM1",4))return false;
    const uint8_t *tail=frame+size-4;
    const uint32_t expected=(uint32_t)tail[0]|((uint32_t)tail[1]<<8)|
        ((uint32_t)tail[2]<<16)|((uint32_t)tail[3]<<24);
    if(frame_crc(frame,size-4)!=expected)return false;
    hmi_live_config_t candidate;
    memcpy(&candidate,frame+4,sizeof candidate);
    bool valid=hmi_live_config_valid(&candidate);
    /* Canonical zero padding is obligatory, even with a valid checksum. */
    if(valid)for(size_t i=0;i<HMI_LIVE_FIELD_COUNT;i++){
        const field_t f=fields[i];
        const char *value=(const char *)&candidate+f.offset;
        for(size_t n=strlen(value)+1;n<f.capacity;n++)
            if(value[n])valid=false;
    }
    if(valid){draft=candidate;set_secret_baseline();}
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

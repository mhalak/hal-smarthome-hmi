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

static void wipe(void *v,size_t n)
{
    volatile unsigned char *p=v;
    while(n--)*p++=0;
}
void hmi_live_editor_cancel(void)
{
    wipe(&original,sizeof original);
    wipe(&draft,sizeof draft);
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
    if(f.secret&&!n&&had_record){
        memcpy(dest,(const char *)&original+f.offset,f.capacity);
    }else{
        memset(dest,0,f.capacity);
        memcpy(dest,text,n);
    }
    return true;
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

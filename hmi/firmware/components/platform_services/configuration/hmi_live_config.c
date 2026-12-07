#include "hmi_live_config.h"
#include <string.h>

typedef struct { const char *key; size_t offset,cap,min; } field_t;
#define FIELD(name, min) {#name,offsetof(hmi_live_config_t,name),sizeof(((hmi_live_config_t *)0)->name),min}
static const field_t fields[]={
    FIELD(hb_ms,1),FIELD(wifi_ssid,1),FIELD(wifi_pass,8),
    FIELD(mqtt_uri,1),FIELD(mqtt_user,1),FIELD(mqtt_pass,1),FIELD(mqtt_cid,0),
    FIELD(t_hb,1),FIELD(t0,1),FIELD(t1,1),FIELD(t2,1)
};
#undef FIELD
#define FIELD_COUNT (sizeof fields/sizeof fields[0])
typedef char record_size_check[sizeof(hmi_live_config_t)==781?1:-1];

static bool ascii_field(const char *value,size_t cap,size_t min)
{
    size_t n=0;
    while(n<cap && value[n]){
        if((unsigned char)value[n]<32 || (unsigned char)value[n]>126)return false;
        ++n;
    }
    return n<cap && n>=min;
}
static bool number(const char *s,unsigned min,unsigned max)
{
    unsigned n=0;
    if(!*s)return false;
    for(;*s;s++){
        if(*s<'0'||*s>'9'||n>max/10)return false;
        n=n*10+(unsigned)(*s-'0');
        if(n>max)return false;
    }
    return n>=min;
}
static bool alnum_ascii(char c)
{
    return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9');
}
static bool uri_valid(const char *p)
{
    if(!strncmp(p,"mqtt://",7))p+=7;
    else if(!strncmp(p,"mqtts://",8))p+=8;
    else return false;
    const char *host=p;
    while(*p&&*p!=':'){
        if(!alnum_ascii(*p)&&*p!='.'&&*p!='-')return false;
        ++p;
    }
    return p!=host&&(!*p||(strlen(p+1)<=5&&number(p+1,1,65535)));
}
bool hmi_live_config_valid(const hmi_live_config_t *v)
{
    if(!v||memcmp(v->version,"HLC1",4))return false;
    for(size_t i=0;i<FIELD_COUNT;i++){
        const field_t *f=&fields[i];
        if(!ascii_field((const char *)v+f->offset,f->cap,f->min))return false;
    }
    if(!number(v->hb_ms,1000,600000)||!uri_valid(v->mqtt_uri))return false;
    for(const char *p=v->mqtt_cid;*p;p++)
        if(!alnum_ascii(*p)&&*p!='_'&&*p!='-')return false;
    const char *topics[]={v->t_hb,v->t0,v->t1,v->t2};
    for(size_t i=0;i<4;i++){
        if(strpbrk(topics[i]," #+"))return false;
        for(size_t j=0;j<i;j++)if(!strcmp(topics[i],topics[j]))return false;
    }
    return true;
}
/* Call only after validation: all fields have a bounded terminator. */
static void normalize(hmi_live_config_t *out,const hmi_live_config_t *v)
{
    memset(out,0,sizeof *out);
    memcpy(out->version,v->version,4);
    for(size_t i=0;i<FIELD_COUNT;i++){
        size_t off=fields[i].offset;
        const char *s=(const char *)v+off;
        memcpy((char *)out+off,s,strlen(s));
    }
}
static void clear_record(hmi_live_config_t *v)
{
    volatile unsigned char *p=(volatile unsigned char *)v;
    for(size_t i=0;i<sizeof *v;i++)p[i]=0;
}
hmi_live_value_status_t hmi_live_config_get(const hmi_live_config_t *v,
    const char *key,char *out,size_t cap)
{
    if(!key||!out||!cap||!hmi_live_config_valid(v))return HMI_LIVE_VALUE_ERROR;
    const char *s=NULL;
    if(!strcmp(key,"transport"))s="mqtt";
    else for(size_t i=0;i<FIELD_COUNT;i++)if(!strcmp(key,fields[i].key)){
        s=(const char *)v+fields[i].offset;break;
    }
    if(!s||!*s)return HMI_LIVE_VALUE_ABSENT;
    size_t n=strlen(s)+1;
    if(n>cap)return HMI_LIVE_VALUE_ERROR;
    memcpy(out,s,n);
    return HMI_LIVE_VALUE_OK;
}
hmi_live_config_status_t hmi_live_config_load(const hmi_storage_port_t *port,
    hmi_live_config_t *out)
{
    if(!out)return HMI_LIVE_CONFIG_FAILED;
    hmi_live_config_t raw,canonical;
    size_t size=0;
    hmi_storage_result_t status=hmi_storage_read(port,"comm","live_config",
        (uint8_t *)&raw,sizeof raw,&size);
    hmi_live_config_status_t result=HMI_LIVE_CONFIG_FAILED;
    if(status==HMI_STORAGE_NOT_FOUND)result=HMI_LIVE_CONFIG_ABSENT;
    else if(status==HMI_STORAGE_OK&&size==sizeof raw&&hmi_live_config_valid(&raw)){
        normalize(&canonical,&raw);
        if(!memcmp(&raw,&canonical,sizeof raw)){*out=raw;result=HMI_LIVE_CONFIG_LOADED;}
    }
    clear_record(&raw);clear_record(&canonical);
    return result;
}
hmi_record_outcome_t hmi_live_config_save(const hmi_storage_port_t *port,
    const hmi_live_config_t *expected,const hmi_live_config_t *candidate)
{
    if(!hmi_live_config_valid(candidate)||(expected&&!hmi_live_config_valid(expected)))
        return HMI_RECORD_BAD_ARGUMENT;
    hmi_live_config_t old,newer,scratch;
    if(expected)normalize(&old,expected);
    normalize(&newer,candidate);
    const hmi_record_store_t store={port,"comm","live_config",sizeof newer};
    const hmi_record_view_t before={expected?(const uint8_t *)&old:NULL,expected?sizeof old:0};
    const hmi_record_view_t after={(const uint8_t *)&newer,sizeof newer};
    hmi_record_store_report_t report;
    hmi_record_outcome_t result=hmi_record_store_reconcile(&store,before,after,
        (uint8_t *)&scratch,sizeof scratch,&report);
    clear_record(&old);clear_record(&newer);clear_record(&scratch);
    return result;
}

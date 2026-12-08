#include "hmi_live_config.h"
#include <stdio.h>
#include <string.h>

typedef struct { const char *key; size_t offset,cap; } field_t;
#define FIELD(name) {#name,offsetof(hmi_live_config_t,name),sizeof(((hmi_live_config_t *)0)->name)}
static const field_t fields[]={
    FIELD(hb_ms),FIELD(wifi_ssid),FIELD(wifi_pass),
    FIELD(mqtt_uri),FIELD(mqtt_user),FIELD(mqtt_pass),FIELD(mqtt_cid),
    FIELD(t_hb),FIELD(t0),FIELD(t1),FIELD(t2),
    FIELD(t3),FIELD(t4),FIELD(t5),FIELD(t6),FIELD(t7),FIELD(t8)
};
#undef FIELD
#define FIELD_COUNT (sizeof fields/sizeof fields[0])
typedef char record_size_check[sizeof(hmi_live_config_t)==1357?1:-1];
typedef char legacy_size_check[offsetof(hmi_live_config_t,t3)==HMI_LIVE_CONFIG_V1_SIZE?1:-1];
enum { TOPIC_COUNT=10 };   /* t_hb, t0..t8 */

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
bool hmi_live_broker_uri_build(char *uri,size_t capacity,const char *host,const char *port,bool tls)
{
    if(!uri||!capacity||!host||!*host||strchr(host,':')||!port||
       strlen(port)>5||!number(port,1,65535))return false;
    int written=snprintf(uri,capacity,"%s://%s:%s",tls?"mqtts":"mqtt",host,port);
    if(written>0&&(size_t)written>=capacity&&!strcmp(port,tls?"8883":"1883"))
        written=snprintf(uri,capacity,"%s://%s",tls?"mqtts":"mqtt",host);
    return written>0&&(size_t)written<capacity&&uri_valid(uri);
}
bool hmi_live_broker_uri_split(const char *uri,char *host,size_t capacity,char port[6],bool *tls)
{
    if(!uri||!host||!capacity||!port||!tls||!uri_valid(uri))return false;
    const bool secure=!strncmp(uri,"mqtts://",8);
    const char *start=uri+(secure?8:7);
    const char *separator=strchr(start,':');
    const size_t size=separator?(size_t)(separator-start):strlen(start);
    if(size>=capacity)return false;
    memcpy(host,start,size);
    host[size]=0;
    strcpy(port,separator?separator+1:(secure?"8883":"1883"));
    *tls=secure;
    return true;
}
bool hmi_live_config_wifi_valid(const hmi_live_config_t *v)
{
    return v && ascii_field(v->wifi_ssid,sizeof v->wifi_ssid,1) &&
           ascii_field(v->wifi_pass,sizeof v->wifi_pass,8);
}

bool hmi_live_config_mqtt_valid(const hmi_live_config_t *v)
{
    if(!v||!ascii_field(v->mqtt_uri,sizeof v->mqtt_uri,1)||!uri_valid(v->mqtt_uri)||
       !ascii_field(v->mqtt_user,sizeof v->mqtt_user,0)||
       !ascii_field(v->mqtt_pass,sizeof v->mqtt_pass,0)||
       !ascii_field(v->mqtt_cid,sizeof v->mqtt_cid,0))return false;
    if(!v->mqtt_user[0]&&v->mqtt_pass[0])return false;
    for(const char *p=v->mqtt_cid;*p;p++)
        if(!alnum_ascii(*p)&&*p!='_'&&*p!='-')return false;
    return true;
}

bool hmi_live_config_sensors_valid(const hmi_live_config_t *v)
{
    if(!v||!ascii_field(v->hb_ms,sizeof v->hb_ms,1)||!number(v->hb_ms,1000,600000))return false;
    const char *topics[TOPIC_COUNT]={v->t_hb,v->t0,v->t1,v->t2,v->t3,v->t4,v->t5,v->t6,v->t7,v->t8};
    for(size_t i=0;i<TOPIC_COUNT;i++){
        if(!ascii_field(topics[i],sizeof v->t_hb,0))return false;
        if(!topics[i][0])continue;
        if(strpbrk(topics[i]," #+"))return false;
        for(size_t j=0;j<i;j++)if(!strcmp(topics[i],topics[j]))return false;
    }
    return true;
}

bool hmi_live_config_valid(const hmi_live_config_t *v)
{
    return v && !memcmp(v->version,"HLC2",4) &&
           hmi_live_config_wifi_valid(v) && hmi_live_config_mqtt_valid(v) && hmi_live_config_sensors_valid(v);
}

static bool pending_valid(const hmi_live_config_t *v)
{
    if(memcmp(v->version,"HLC2",4))return false;
    for(size_t i=0;i<FIELD_COUNT;i++){
        const field_t *f=&fields[i];
        if(!ascii_field((const char *)v+f->offset,f->cap,0))return false;
    }
    const bool wifi=hmi_live_config_wifi_valid(v);
    const bool mqtt=hmi_live_config_mqtt_valid(v);
    return !(wifi&&mqtt)&&hmi_live_config_sensors_valid(v)&&
           (wifi||(!v->wifi_ssid[0]&&!v->wifi_pass[0]))&&
           (mqtt||(!v->mqtt_uri[0]&&!v->mqtt_user[0]&&!v->mqtt_pass[0]&&!v->mqtt_cid[0]));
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
static void clear_bytes(void *v,size_t n)
{
    volatile unsigned char *p=(volatile unsigned char *)v;
    for(size_t i=0;i<n;i++)p[i]=0;
}
static void clear_record(hmi_live_config_t *v)
{
    clear_bytes(v,sizeof *v);
}
bool hmi_live_config_upgrade(const void *bytes,size_t size,hmi_live_config_t *out)
{
    if(!bytes||!out)return false;
    if(size==sizeof *out&&!memcmp(bytes,"HLC2",4)){
        memcpy(out,bytes,size);
        return true;
    }
    if(size==HMI_LIVE_CONFIG_V1_SIZE&&!memcmp(bytes,"HLC1",4)){
        memset(out,0,sizeof *out);
        memcpy(out,bytes,size);
        memcpy(out->version,"HLC2",4);
        return true;
    }
    return false;
}
/* A record without phase topics is what a stored V1 record upgrades to. */
static bool legacy_shape(const hmi_live_config_t *v)
{
    const char *phase[]={v->t3,v->t4,v->t5,v->t6,v->t7,v->t8};
    for(size_t i=0;i<6;i++)if(phase[i][0])return false;
    return true;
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
static hmi_live_config_status_t load(const hmi_storage_port_t *port,
    hmi_live_config_t *out,const char *key,bool pending)
{
    if(!out)return HMI_LIVE_CONFIG_FAILED;
    /* Static, not on the caller's stack: callers are serialized (see the header). */
    static hmi_live_config_t bytes,raw,canonical;
    size_t size=0;
    hmi_storage_result_t status=hmi_storage_read(port,"comm",key,
        (uint8_t *)&bytes,sizeof bytes,&size);
    hmi_live_config_status_t result=HMI_LIVE_CONFIG_FAILED;
    if(status==HMI_STORAGE_NOT_FOUND)result=HMI_LIVE_CONFIG_ABSENT;
    else if(status==HMI_STORAGE_OK&&hmi_live_config_upgrade(&bytes,size,&raw)&&
            (pending?pending_valid(&raw):hmi_live_config_valid(&raw))){
        normalize(&canonical,&raw);
        if(!memcmp(&raw,&canonical,sizeof raw)){*out=raw;result=HMI_LIVE_CONFIG_LOADED;}
    }
    clear_record(&bytes);clear_record(&raw);clear_record(&canonical);
    return result;
}
static hmi_record_outcome_t save(const hmi_storage_port_t *port,
    const hmi_live_config_t *expected,const hmi_live_config_t *candidate,const char *key,bool pending)
{
    if(!candidate || !(pending?pending_valid(candidate):hmi_live_config_valid(candidate)) ||
       (expected && !(pending?pending_valid(expected):hmi_live_config_valid(expected))))
        return HMI_RECORD_BAD_ARGUMENT;
    static hmi_live_config_t old,newer,scratch;   /* serialized callers; wiped below */
    if(expected)normalize(&old,expected);
    normalize(&newer,candidate);
    const hmi_record_store_t store={port,"comm",key,sizeof newer};
    const hmi_record_view_t before={expected?(const uint8_t *)&old:NULL,expected?sizeof old:0};
    const hmi_record_view_t after={(const uint8_t *)&newer,sizeof newer};
    hmi_record_store_report_t report;
    hmi_record_outcome_t result=hmi_record_store_reconcile(&store,before,after,
        (uint8_t *)&scratch,sizeof scratch,&report);
    if(result==HMI_RECORD_RECOVERY_REQUIRED&&!report.commit_attempted&&expected&&legacy_shape(&old)){
        /* The expected record may still be stored in its V1 form: replace that one. */
        uint8_t legacy[HMI_LIVE_CONFIG_V1_SIZE];
        memcpy(legacy,&old,sizeof legacy);
        memcpy(legacy,"HLC1",4);
        const hmi_record_view_t stored={legacy,sizeof legacy};
        result=hmi_record_store_reconcile(&store,stored,after,(uint8_t *)&scratch,sizeof scratch,&report);
        clear_bytes(legacy,sizeof legacy);
    }
    clear_record(&old);clear_record(&newer);clear_record(&scratch);
    return result;
}


hmi_live_config_status_t hmi_live_config_load(const hmi_storage_port_t *port,hmi_live_config_t *out)
{
    return load(port,out,"live_config",false);
}

hmi_live_config_status_t hmi_live_config_load_pending(const hmi_storage_port_t *port,hmi_live_config_t *out)
{
    return load(port,out,"live_pending",true);
}

hmi_record_outcome_t hmi_live_config_save(const hmi_storage_port_t *port,
    const hmi_live_config_t *expected,const hmi_live_config_t *candidate)
{
    return save(port,expected,candidate,"live_config",false);
}

hmi_record_outcome_t hmi_live_config_save_pending(const hmi_storage_port_t *port,
    const hmi_live_config_t *expected,const hmi_live_config_t *candidate)
{
    return save(port,expected,candidate,"live_pending",true);
}

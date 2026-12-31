#include "hmi_live_config.h"
#include <stdio.h>
#include <string.h>

/* Stable wire indices, shared by boot and the source selector. */
static const char *const link_baud[]={"1200","2400","4800","9600","19200","38400","57600","115200"};
static const char *const link_parity[]={"none","even","odd"};
/* Preserve the eight-byte selector. The tag selects the Energy bank layout.
 * Earlier firmware rejects HTR2 to prevent decoding the wrong bank. */
enum { LINK_BYTES=8 };
static void encode_link(const hmi_live_link_t *link,uint8_t record[LINK_BYTES])
{
    memcpy(record,link->energy_version==2?"HTR2":"HTR1",4);
    record[4]=link->rtu;
    record[5]=link->slave;
    record[6]=link->baud;
    record[7]=link->parity;
}

static bool link_valid(const hmi_live_link_t *link)
{
    return link && (link->energy_version==1 || link->energy_version==2) && link->rtu<=1 &&
        (!link->rtu || link->slave) && link->slave<=247 &&
        link->baud<sizeof link_baud/sizeof *link_baud &&
        link->parity<sizeof link_parity/sizeof *link_parity;
}

hmi_live_config_status_t hmi_live_link_load(const hmi_storage_port_t *port,hmi_live_link_t *out)
{
    if(!out)return HMI_LIVE_CONFIG_FAILED;
    uint8_t record[LINK_BYTES];
    size_t n=0;
    const hmi_storage_result_t status=hmi_storage_read(port,"comm","live_link",record,sizeof record,&n);
    if(status==HMI_STORAGE_NOT_FOUND){
        *out=(hmi_live_link_t){.baud=4,.parity=1,.energy_version=1};
        return HMI_LIVE_CONFIG_ABSENT;
    }
    if(status!=HMI_STORAGE_OK || n!=LINK_BYTES || memcmp(record,"HTR",3))return HMI_LIVE_CONFIG_FAILED;
    const hmi_live_link_t link={.rtu=record[4],.slave=record[5],.baud=record[6],.parity=record[7],
                                .energy_version=(uint8_t)(record[3]-'0')};
    if(!link_valid(&link))return HMI_LIVE_CONFIG_FAILED;
    *out=link;
    return HMI_LIVE_CONFIG_LOADED;
}

hmi_record_outcome_t hmi_live_link_save(const hmi_storage_port_t *port,
    const hmi_live_link_t *expected,const hmi_live_link_t *candidate)
{
    if(!link_valid(candidate) || (expected && !link_valid(expected)))return HMI_RECORD_BAD_ARGUMENT;
    const hmi_record_store_t store={port,"comm","live_link",LINK_BYTES};
    uint8_t old[LINK_BYTES],next[LINK_BYTES],scratch[LINK_BYTES];
    if(expected)encode_link(expected,old);
    encode_link(candidate,next);
    const hmi_record_view_t before={expected?old:NULL,expected?LINK_BYTES:0};
    const hmi_record_view_t after={next,LINK_BYTES};
    hmi_record_store_report_t report;
    return hmi_record_store_reconcile(&store,before,after,scratch,sizeof scratch,&report);
}

hmi_live_value_status_t hmi_live_link_get(const hmi_live_link_t *link,
    const char *key,char *out,size_t cap)
{
    if(!key || !out || !cap || !link_valid(link))return HMI_LIVE_VALUE_ERROR;
    const char *s;
    char slave[4];
    if(!strcmp(key,"transport"))s=link->rtu?"modbus_rtu":"mqtt";
    else if(!link->rtu)return HMI_LIVE_VALUE_ABSENT;
    else if(!strcmp(key,"rtu_base"))s="1000";
    else if(!strcmp(key,"rtu_energy_v"))s=link->energy_version==2?"2":"1";
    else if(!strcmp(key,"rtu_slave")){
        snprintf(slave,sizeof slave,"%u",(unsigned)link->slave);
        s=slave;
    }else if(!strcmp(key,"rtu_baud"))s=link_baud[link->baud];
    else if(!strcmp(key,"rtu_par"))s=link_parity[link->parity];
    else return HMI_LIVE_VALUE_ABSENT;
    const size_t n=strlen(s)+1;
    if(n>cap)return HMI_LIVE_VALUE_ERROR;
    memcpy(out,s,n);
    return HMI_LIVE_VALUE_OK;
}

typedef struct { const char *key; size_t offset,cap; } field_t;
#define FIELD(name) {#name,offsetof(hmi_live_config_t,name),sizeof(((hmi_live_config_t *)0)->name)}
static const field_t fields[]={
    FIELD(hb_ms),FIELD(wifi_ssid),FIELD(wifi_pass),
    FIELD(mqtt_uri),FIELD(mqtt_user),FIELD(mqtt_pass),FIELD(mqtt_cid),
    FIELD(t_energy)
};
#undef FIELD
#define FIELD_COUNT (sizeof fields/sizeof fields[0])
typedef char record_size_check[sizeof(hmi_live_config_t)==493?1:-1];
typedef char common_size_check[offsetof(hmi_live_config_t,t_energy)==HMI_LIVE_CONFIG_COMMON_SIZE?1:-1];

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
bool hmi_live_broker_port_valid(const char *port)
{
    return port && strlen(port)<=5 && number(port,1,65535);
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
    return p!=host&&(!*p||hmi_live_broker_port_valid(p+1));
}
bool hmi_live_broker_uri_build(char *uri,size_t capacity,const char *host,const char *port,bool tls)
{
    if(!uri||!capacity||!host||!*host||strchr(host,':')||
       !hmi_live_broker_port_valid(port))return false;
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
    return ascii_field(v->t_energy,sizeof v->t_energy,0)&&!strpbrk(v->t_energy," #+");
}

bool hmi_live_config_valid(const hmi_live_config_t *v)
{
    return v && !memcmp(v->version,"HLC3",4) &&
           hmi_live_config_wifi_valid(v) && hmi_live_config_mqtt_valid(v) && hmi_live_config_sensors_valid(v);
}

static bool pending_valid(const hmi_live_config_t *v)
{
    if(memcmp(v->version,"HLC3",4))return false;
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
    if(size==sizeof *out&&!memcmp(bytes,"HLC3",4)){
        memcpy(out,bytes,size);
        return true;
    }
    if((size==HMI_LIVE_CONFIG_V1_SIZE&&!memcmp(bytes,"HLC1",4))||
       (size==HMI_LIVE_CONFIG_V2_SIZE&&!memcmp(bytes,"HLC2",4))){
        memset(out,0,sizeof *out);
        memcpy(out,bytes,HMI_LIVE_CONFIG_COMMON_SIZE);   /* per-signal topics are dropped */
        memcpy(out->version,"HLC3",4);
        return true;
    }
    return false;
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
    static uint8_t bytes[HMI_LIVE_CONFIG_V2_SIZE];   /* room for an older, larger record */
    static hmi_live_config_t raw,canonical;
    size_t size=0;
    hmi_storage_result_t status=hmi_storage_read(port,"comm",key,bytes,sizeof bytes,&size);
    hmi_live_config_status_t result=HMI_LIVE_CONFIG_FAILED;
    if(status==HMI_STORAGE_NOT_FOUND)result=HMI_LIVE_CONFIG_ABSENT;
    else if(status==HMI_STORAGE_OK&&hmi_live_config_upgrade(bytes,size,&raw)&&
            (pending?pending_valid(&raw):hmi_live_config_valid(&raw))){
        normalize(&canonical,&raw);
        if(!memcmp(&raw,&canonical,sizeof raw)){*out=raw;result=HMI_LIVE_CONFIG_LOADED;}
    }
    clear_bytes(bytes,sizeof bytes);clear_record(&raw);clear_record(&canonical);
    return result;
}
static hmi_record_outcome_t save(const hmi_storage_port_t *port,
    const hmi_live_config_t *expected,const hmi_live_config_t *candidate,const char *key,bool pending)
{
    if(!candidate || !(pending?pending_valid(candidate):hmi_live_config_valid(candidate)) ||
       (expected && !(pending?pending_valid(expected):hmi_live_config_valid(expected))))
        return HMI_RECORD_BAD_ARGUMENT;
    static hmi_live_config_t old,newer,scratch;   /* serialized callers; wiped below */
    static uint8_t stored[HMI_LIVE_CONFIG_V2_SIZE],stored_scratch[HMI_LIVE_CONFIG_V2_SIZE];
    static hmi_live_config_t upgraded;
    if(expected)normalize(&old,expected);
    normalize(&newer,candidate);
    const hmi_record_store_t store={port,"comm",key,sizeof newer};
    const hmi_record_view_t before={expected?(const uint8_t *)&old:NULL,expected?sizeof old:0};
    const hmi_record_view_t after={(const uint8_t *)&newer,sizeof newer};
    hmi_record_store_report_t report;
    hmi_record_outcome_t result=hmi_record_store_reconcile(&store,before,after,
        (uint8_t *)&scratch,sizeof scratch,&report);
    if(result==HMI_RECORD_RECOVERY_REQUIRED&&!report.commit_attempted&&expected){
        /* The expected record may still be stored in an older form (V1 or V2): replace that one,
         * but only when it is exactly what the expected record was loaded from. */
        size_t size=0;
        if(hmi_storage_read(port,"comm",key,stored,sizeof stored,&size)==HMI_STORAGE_OK&&
           size!=sizeof upgraded&&hmi_live_config_upgrade(stored,size,&upgraded)&&!memcmp(&upgraded,&old,sizeof old)){
            const hmi_record_store_t legacy_store={port,"comm",key,sizeof stored};   /* the old record is larger */
            const hmi_record_view_t legacy={stored,size};
            result=hmi_record_store_reconcile(&legacy_store,legacy,after,stored_scratch,sizeof stored_scratch,&report);
        }
        clear_bytes(stored,sizeof stored);clear_bytes(stored_scratch,sizeof stored_scratch);
        clear_record(&upgraded);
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

#include "hmi_storage_port.h"
#include <stdbool.h>

static bool valid_key(const char *s)
{
    if(!s||!*s)return false;
    for(size_t i=0;i<16;i++){
        const unsigned char c=(unsigned char)s[i];
        if(!c)return true;
        if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'))return false;
    }
    return false;
}
hmi_storage_result_t hmi_storage_read(const hmi_storage_port_t *p,const char *ns,
                                     const char *key,uint8_t *out,size_t cap,size_t *written)
{
    if(!p||!p->read||!valid_key(ns)||!valid_key(key)||!written||
       (cap&&!out)||cap>HMI_STORAGE_MAX_RECORD_BYTES)return HMI_STORAGE_BAD_ARGUMENT;
    size_t n=0;
    const hmi_storage_result_t result=p->read(p->context,ns,key,out,cap,&n);
    if(result==HMI_STORAGE_OK||result==HMI_STORAGE_BUFFER_TOO_SMALL){
        if(!n||n>HMI_STORAGE_MAX_RECORD_BYTES)return HMI_STORAGE_BAD_RECORD;
        if((result==HMI_STORAGE_OK&&n>cap)||(result==HMI_STORAGE_BUFFER_TOO_SMALL&&n<=cap))
            return HMI_STORAGE_BAD_RECORD;
        *written=n;
    }
    return result;
}
hmi_storage_result_t hmi_storage_commit(const hmi_storage_port_t *p,const char *ns,
                                       const char *key,const uint8_t *data,size_t size)
{
    if(!p||!p->commit||!valid_key(ns)||!valid_key(key)||!data||!size||
       size>HMI_STORAGE_MAX_RECORD_BYTES)return HMI_STORAGE_BAD_ARGUMENT;
    return p->commit(p->context,ns,key,data,size);
}

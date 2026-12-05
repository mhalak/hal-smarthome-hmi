#include "hmi_record_store.h"
#include <string.h>

static bool view_valid(hmi_record_view_t v,size_t max_bytes)
{
    return v.size<=max_bytes&&((v.size&&v.bytes)||(!v.size&&!v.bytes));
}
static bool equals(hmi_storage_result_t status,const uint8_t *data,size_t size,
                   hmi_record_view_t expected)
{
    if(!expected.size)return status==HMI_STORAGE_NOT_FOUND;
    return status==HMI_STORAGE_OK&&size==expected.size&&
        memcmp(data,expected.bytes,size)==0;
}
hmi_record_outcome_t hmi_record_store_reconcile(const hmi_record_store_t *s,
    hmi_record_view_t old,hmi_record_view_t candidate,
    uint8_t *scratch,size_t scratch_cap,hmi_record_store_report_t *report)
{
    if(!s||!s->port||!s->port->read||!s->port->commit||!s->ns||!s->key||
       !scratch||!report||!s->max_bytes||s->max_bytes>HMI_STORAGE_MAX_RECORD_BYTES||
       scratch_cap<s->max_bytes||!view_valid(old,s->max_bytes)||
       !view_valid(candidate,s->max_bytes)||!candidate.size)
        return HMI_RECORD_BAD_ARGUMENT;
    hmi_record_store_report_t result={0};
    result.after_read=HMI_STORAGE_UNAVAILABLE;
    result.commit_result=HMI_STORAGE_UNAVAILABLE;
    size_t actual=0;
    result.before_read=hmi_storage_read(s->port,s->ns,s->key,scratch,s->max_bytes,&actual);
    if(result.before_read==HMI_STORAGE_BAD_ARGUMENT)return HMI_RECORD_BAD_ARGUMENT;
    if(equals(result.before_read,scratch,actual,candidate)){
        *report=result;
        return HMI_RECORD_NEW;
    }
    if(!equals(result.before_read,scratch,actual,old)){
        *report=result;
        return HMI_RECORD_RECOVERY_REQUIRED;
    }
    result.commit_attempted=true;
    result.commit_result=hmi_storage_commit(s->port,s->ns,s->key,candidate.bytes,candidate.size);
    /* Even a nominally successful write requires verification; a failure
     * is not proof of rollback. Compare complete bytes, not just CRC/revision. */
    actual=0;
    result.after_read_attempted=true;
    result.after_read=hmi_storage_read(s->port,s->ns,s->key,scratch,s->max_bytes,&actual);
    *report=result;
    if(equals(result.after_read,scratch,actual,candidate))return HMI_RECORD_NEW;
    if(equals(result.after_read,scratch,actual,old))return HMI_RECORD_OLD;
    return HMI_RECORD_RECOVERY_REQUIRED;
}

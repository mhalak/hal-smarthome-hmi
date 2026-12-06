#include "test_manifest_owner.h"
#include "hmi_climate_schema.h"
#include "hmi_manifest_wire.h"

bool test_manifest_owner_boot(test_manifest_owner_t *owner, gmr_t *registry,
    uint16_t static_handles, const gmr_ledger_config_t *range,
    const comm_span_t *spans, size_t count, const hmi_record_store_t *store)
{
    if(!owner || owner->config || !static_handles || count>3 || (count&&!spans))return false;
    owner->reserved[0]=(gmr_reserved_range_t){1,static_handles,0,0};
    for(size_t i=0;i<count;i++){
        if(spans[i].first>UINT16_MAX || !spans[i].words ||
            spans[i].words>65536u-spans[i].first)return false;
        owner->reserved[i+1]=(gmr_reserved_range_t){0,0,(uint16_t)spans[i].first,spans[i].words};
    }
    hmi_gmr_config_t *c=hmi_gmr_config_create(registry,hmi_climate_schema(false),1,
        range,owner->reserved,count+1,store);
    if(!c)return false;
    if(hmi_gmr_config_boot(c)!=HMI_GMR_CONFIG_OK){hmi_gmr_config_destroy(c);return false;}
    owner->config=c;
    return true;
}
hmi_gmr_config_status_t test_manifest_owner_apply(test_manifest_owner_t *owner,
    uint64_t revision, const uint8_t *data, size_t length)
{
    if(!owner)return HMI_GMR_CONFIG_REJECTED;
    return hmi_manifest_wire_apply(owner->config,hmi_climate_schema(false),1,revision,data,length);
}

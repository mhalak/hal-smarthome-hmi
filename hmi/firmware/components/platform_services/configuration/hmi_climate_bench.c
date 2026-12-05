#include "hmi_climate_bench.h"
#include "hmi_climate_schema.h"

static const gmr_ledger_config_t range={4,32,10000,GMR_LEDGER_TEXT_WORDS};
/* Bench Energy occupies handles 1..3; it has no physical mappings.
 * No RTU or MQTT driver is started in this firmware variant. */
static const gmr_reserved_range_t reserved[]={{1,3,0,0}};
static const gmr_collection_meta_t floor_a={"floor",GMR_TEXT,{.text="Ground floor"}};
static const gmr_collection_meta_t floor_b={"floor",GMR_TEXT,{.text="Upper floor"}};
static const gmr_collection_instance_t seed[]={
    {"sample_a","Demo living room",&floor_a,1},
    {"sample_b","Demo bedroom",&floor_b,1}
};
static const gmr_collection_manifest_entry_t entry={"climate.zones",1,seed,2};
static const gmr_collection_manifest_t manifest={1,&entry,1};

hmi_gmr_config_status_t hmi_climate_bench_boot(gmr_t *r,const hmi_record_store_t *store,
                                            hmi_gmr_config_t **out)
{
    if(!r||!store||!out||*out)return HMI_GMR_CONFIG_REJECTED;
    hmi_gmr_config_t *c=hmi_gmr_config_create(r,hmi_climate_schema(true),1,&range,reserved,1,store);
    if(!c)return HMI_GMR_CONFIG_REJECTED;
    hmi_gmr_config_status_t status=hmi_gmr_config_boot(c);
    if(status==HMI_GMR_CONFIG_OK&&hmi_gmr_config_revision(c)==0)
        status=hmi_gmr_config_apply(c,&manifest);
    if(status!=HMI_GMR_CONFIG_OK){
        hmi_gmr_config_destroy(c);
        return status;
    }
    *out=c;
    return HMI_GMR_CONFIG_OK;
}

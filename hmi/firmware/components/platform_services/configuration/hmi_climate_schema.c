#include "hmi_climate_schema.h"

#define FIELD(ID,UNIT,TYPE,READ,WRITE,TTL,BOUNDED,MIN,MAX) \
    {ID,UNIT,TYPE,READ,WRITE,TTL,BOUNDED,MIN,MAX}
#define ZONE_FIELDS(READ,WRITE) \
    FIELD("temperature","C",GMR_F32,READ,WRITE,30000,true,-100,100), \
    FIELD("humidity","%",GMR_F32,READ,WRITE,30000,true,0,100), \
    FIELD("setpoint","C",GMR_F32,READ,WRITE,30000,true,-100,100), \
    FIELD("valve_state","",GMR_BOOL,READ,WRITE,30000,false,0,0)
static const gmr_collection_field_t production_fields[]={
    ZONE_FIELDS(GMR_LOCAL|GMR_TRANSPORT|GMR_SYSTEM,GMR_TRANSPORT)
};
static const gmr_collection_field_t bench_fields[]={
    ZONE_FIELDS(GMR_LOCAL|GMR_SYSTEM|GMR_SIMULATOR,GMR_SIMULATOR)
};
static const gmr_collection_meta_def_t metadata[]={{"floor",GMR_TEXT,true}};
static const gmr_collection_schema_t production={"climate.zones",1,production_fields,4,metadata,1};
static const gmr_collection_schema_t simulator={"climate.zones",1,bench_fields,4,metadata,1};
const gmr_collection_schema_t *hmi_climate_schema(bool bench)
{
    return bench?&simulator:&production;
}

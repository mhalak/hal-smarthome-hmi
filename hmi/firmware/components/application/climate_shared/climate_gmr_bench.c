#include "climate_gmr_bench.h"
#include "gmr_data.h"
#include "gmr_registry.h"
#include <stdio.h>
#include <string.h>

/* Single serialized bench producer; avoid a large GUI stack allocation. */
static gmr_update_t updates[CLIMATE_GMR_MAX_ZONES*4];
gmr_result_t climate_gmr_bench_publish(hmi_gmr_config_t *config,gmr_t *r,
    uint64_t now,climate_gmr_workspace_t *w,climate_gmr_snapshot_t *snapshot)
{
    gmr_result_t result=climate_gmr_read(config,r,now,w,snapshot);
    if(result!=GMR_OK||!snapshot->count)return result;
    static const char *const fields[]={"temperature","humidity","setpoint","valve_state"};
    for(size_t i=0;i<snapshot->count;i++){
        for(size_t j=0;j<4;j++){
            gmr_update_t *u=&updates[i*4+j];*u=(gmr_update_t){0};
            char name[GMR_NAME_CAP];
            int n=snprintf(name,sizeof name,"climate.zones.%s.%s",snapshot->identity[i].id,fields[j]);
            if(n<=0||(size_t)n>=sizeof name)return GMR_BAD_ARGUMENT;
            result=gmr_find(r,GMR_LOCAL,name,&u->handle);
            if(result!=GMR_OK)return result;
            u->sample.type=j==3?GMR_BOOL:GMR_F32;u->sample.quality=GMR_VALID;u->sample.received_ms=now;
            if(j==3)u->sample.value.boolean=(uint8_t)(i%2==0);
            else u->sample.value.f32=j==0?21.0f+(float)(i%6)*0.5f:j==1?45.0f+(float)(i%10):22.0f;
        }
    }
    return gmr_write_batch_fenced(r,GMR_SIMULATOR,updates,snapshot->count*4,snapshot->registry_revision);
}

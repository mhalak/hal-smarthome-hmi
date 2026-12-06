#include "climate_gmr.h"
#include "gmr_registry.h"
#include "gmr_data.h"
#include <stdio.h>
#include <string.h>

static hvac_reading_t reading(const gmr_sample_t *s)
{
    switch(s->quality){
    case GMR_MISSING:return (hvac_reading_t){HVAC_MISSING,NAN};
    case GMR_STALE:return (hvac_reading_t){HVAC_STALE,NAN};
    case GMR_VALID:
        if(s->type==GMR_F32&&isfinite(s->value.f32)&&s->value.f32>=-100&&s->value.f32<=100)
            return (hvac_reading_t){HVAC_VALID,s->value.f32};
        break;
    default:break;
    }
    return (hvac_reading_t){HVAC_INVALID,NAN};
}
gmr_result_t climate_gmr_read(hmi_gmr_config_t *config,gmr_t *r,uint64_t now,
    climate_gmr_workspace_t *w,climate_gmr_snapshot_t *out)
{
    if(!out)return GMR_BAD_ARGUMENT;
    out->count=0;out->manifest_revision=0;out->registry_revision=0;
    if(!config||!r||!w)return GMR_BAD_ARGUMENT;
    hmi_collection_page_t first={0},page={0};
    size_t offset=0;
    do{
        gmr_result_t result=hmi_gmr_config_query(config,"climate.zones",offset,
            offset?&first:NULL,w->rows,HMI_COLLECTION_PAGE_MAX,&page);
        if(result!=GMR_OK)return result;
        if(!offset)first=page;
        if(page.schema_version!=1)return GMR_CONFLICT;
        if(page.total>CLIMATE_GMR_MAX_ZONES)return GMR_CAPACITY;
        for(size_t j=0;j<page.written;j++){
            const size_t i=offset+j;
            const hmi_collection_row_t *row=&w->rows[j];
            climate_gmr_identity_t *id=&out->identity[i];
            memcpy(id->id,row->id,sizeof id->id);memcpy(id->label,row->label,sizeof id->label);
            bool found=false;
            for(size_t k=0;k<row->metadata_count;k++){
                if(strcmp(row->metadata[k].id,"floor"))continue;
                if(row->metadata[k].type!=GMR_TEXT)return GMR_TYPE_MISMATCH;
                memcpy(id->floor,row->metadata[k].value.text,sizeof id->floor);found=true;break;
            }
            if(!found)return GMR_NOT_FOUND;
            char name[GMR_NAME_CAP];
            const int n=snprintf(name,sizeof name,"climate.zones.%s.temperature",id->id);
            if(n<=0||(size_t)n>=sizeof name)return GMR_BAD_ARGUMENT;
            result=gmr_find(r,GMR_LOCAL,name,&w->handles[i]);
            if(result!=GMR_OK)return result;
            gmr_descriptor_t descriptor;
            result=gmr_describe(r,GMR_LOCAL,w->handles[i],&descriptor);
            if(result!=GMR_OK)return result;
            if(strcmp(descriptor.name,name)||descriptor.type!=GMR_F32||strcmp(descriptor.unit,"C"))
                return GMR_TYPE_MISMATCH;
        }
        offset=page.next_offset;
    }while(page.has_more);
    if(offset){
        const gmr_result_t result=gmr_read_batch_fenced(r,GMR_LOCAL,w->handles,offset,now,
            first.registry_revision,w->samples,NULL);
        if(result!=GMR_OK)return result;
    }else{
        gmr_versions_t v;
        if(gmr_versions(r,&v)!=GMR_OK||v.revision!=first.registry_revision)return GMR_CONFLICT;
    }
    for(size_t i=0;i<offset;i++){
        climate_gmr_identity_t *id=&out->identity[i];
        out->zones[i]=(indoor_zone_t){id->id,id->label,id->floor,reading(&w->samples[i])};
    }
    out->count=offset;out->manifest_revision=first.manifest_revision;out->registry_revision=first.registry_revision;
    return GMR_OK;
}

bool climate_gmr_poll(climate_gmr_poll_state_t *state,hmi_gmr_config_t *config,gmr_t *registry,
    bool time_ok,uint64_t now,climate_gmr_workspace_t *work,climate_gmr_snapshot_t *out,
    climate_gmr_producer_fn producer)
{
    if(!state||!out)return false;
    out->count=0;out->manifest_revision=0;out->registry_revision=0;
    if(time_ok&&config&&registry&&work&&
       (!producer||producer(config,registry,now,work,out)==GMR_OK))
        (void)climate_gmr_read(config,registry,now,work,out);
    else {
        /* The producer may have filled a pre-write view before failing. */
        out->count=0;out->manifest_revision=0;out->registry_revision=0;
    }
    bool changed=!state->initialized||state->count!=out->count||
        state->manifest_revision!=out->manifest_revision||state->registry_revision!=out->registry_revision;
    for(size_t i=0;i<out->count;i++){
        const hvac_reading_t next=out->zones[i].temperature;
        const hvac_reading_t previous=state->readings[i];
        if(previous.state!=next.state||(next.state==HVAC_VALID&&previous.value!=next.value))
            changed=true;
        state->readings[i]=next;
    }
    state->initialized=true;state->count=out->count;
    state->manifest_revision=out->manifest_revision;state->registry_revision=out->registry_revision;
    return changed;
}

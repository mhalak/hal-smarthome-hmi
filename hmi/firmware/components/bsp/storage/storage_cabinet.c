#include "hmi_storage_port.h"
#include "esp_partition.h"
#include <stdbool.h>
#include <string.h>

/* Stable mapping through reset. Never initialize or erase unknown flash. */
const uint8_t *hmi_storage_cabinet_map(size_t *length)
{
    static const void *mapped;
    static esp_partition_mmap_handle_t handle;
    if(!length)return NULL;
    *length=0;
    if(!mapped){
        const esp_partition_t *p=esp_partition_find_first(ESP_PARTITION_TYPE_DATA,0x40,"cabinet");
        if(!p || p->size!=0x80000 || p->address!=0x460000)return NULL;
        /* Both wire versions are decodable. Only use the prefix to avoid
         * mapping empty flash. The catalog checks each slot's CRC and fields. */
        bool populated=false;
        for(unsigned slot=0;slot<2;slot++){
            uint8_t tag[4];
            if(esp_partition_read(p,slot*0x40000,tag,sizeof tag)==ESP_OK &&
               (!memcmp(tag,"CBI1",sizeof tag) || !memcmp(tag,"CBI2",sizeof tag))){
                populated=true;
                break;
            }
        }
        const void *view=NULL;
        if(!populated || esp_partition_mmap(p,0,p->size,ESP_PARTITION_MMAP_DATA,&view,&handle)!=ESP_OK)
            return NULL;
        mapped=view;
    }
    *length=0x80000;
    return mapped;
}

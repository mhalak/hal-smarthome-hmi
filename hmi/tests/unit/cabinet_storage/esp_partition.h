#pragma once

#include <assert.h>
#include <stdbool.h>
#include <string.h>

/* Only read-only operations exist on this synthetic partition. */
typedef struct { size_t address, size; } esp_partition_t;
typedef int esp_partition_mmap_handle_t;
enum { ESP_PARTITION_TYPE_DATA, ESP_PARTITION_MMAP_DATA, ESP_OK=0 };
extern unsigned char image[0x80000];
extern const char *fault;
extern unsigned reads, maps, lookups;

static const esp_partition_t *esp_partition_find_first(int type, int subtype, const char *name)
{
    static esp_partition_t part={0x460000,0x80000};
    ++lookups;
    assert(type==ESP_PARTITION_TYPE_DATA && subtype==0x40 && !strcmp(name,"cabinet"));
    if(!strcmp(fault,"missing"))return NULL;
    if(!strcmp(fault,"short"))part.size-=0x1000;
    if(!strcmp(fault,"moved"))part.address-=0x1000;
    return &part;
}

static int esp_partition_read(const esp_partition_t *p, size_t offset, void *dst, size_t n)
{
    assert(p && (offset==0 || offset==0x40000) && n==4);
    ++reads;
    if(!strcmp(fault,"read") || (!strcmp(fault,"left") && !offset))return -1;
    memcpy(dst,image+offset,n);
    return ESP_OK;
}

static int esp_partition_mmap(const esp_partition_t *p, size_t off, size_t n, int type,
                              const void **out, esp_partition_mmap_handle_t *handle)
{
    ++maps;
    assert(p && !off && n==sizeof image && type==ESP_PARTITION_MMAP_DATA);
    *out=image;
    *handle=1;
    /* The caller can only use outputs after a successful operation. */
    return !strcmp(fault,"retry") && maps==1 ? -1 : ESP_OK;
}

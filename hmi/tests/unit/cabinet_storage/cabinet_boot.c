#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "hmi_storage_port.h"
#include "cabinet_store.h"
#include "product_ui.h"

unsigned char image[0x80000];
const char *fault;
unsigned reads, maps, lookups;

int main(int argc, char **argv)
{
    assert(argc==4);
    fault=argv[2];
    FILE *f=fopen(argv[1],"rb");
    assert(f && fread(image,1,sizeof image,f)==sizeof image);
    fclose(f);
    size_t n=1;
    assert(!hmi_storage_cabinet_map(NULL) && !lookups && !cab_store_current());
    const uint8_t *mapped=hmi_storage_cabinet_map(&n);
    if(!strcmp(fault,"retry")){
        assert(!mapped && !n && maps==1);
        mapped=hmi_storage_cabinet_map(&n);
        if(maps!=2)return 8;
    }
    if(!mapped){
        assert(!n && !maps);
        if(!strcmp(fault,"missing") || !strcmp(fault,"moved") || !strcmp(fault,"short"))
            assert(!reads);
        return strcmp(argv[3],"unmapped") ? 7 : 0;
    }
    assert(mapped==image && n==sizeof image && strcmp(argv[3],"unmapped"));
    unsigned calls=lookups;
    size_t size=0;
    assert(hmi_storage_cabinet_map(&size)==mapped && size==n && calls==lookups);
    assert(!product_ui_load_cabinet(mapped,n-1));
    bool ok=product_ui_load_cabinet(mapped,n);
    const cab_catalog_t *cat=cab_store_current();
    if(!strcmp(argv[3],"invalid")){
        assert(!ok && !cat);
        return 0;
    }
    assert(ok && cat && cat->count==9);
    const cab_record_t *r=cab_lookup(cat,"R51");
    assert(r && !strcmp(r->name,argv[3]));
    if(!strcmp(argv[3],"Study shutter"))assert(!r->voltage && !r->supply);
    else assert(r->voltage && !strcmp(r->voltage,"12 V") && !strcmp(r->supply,"PS1"));
    assert(!product_ui_load_cabinet(mapped,n));
    assert(cab_store_current()==cat && cab_lookup(cat,"R51")==r);
    return 0;
}

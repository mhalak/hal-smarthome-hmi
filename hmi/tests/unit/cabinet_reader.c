#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "cabinet_store.h"

int main(int argc,char **argv)
{
    assert(argc==3);
    static unsigned char slots[0x80000];
    FILE *f=fopen(argv[1],"rb");
    assert(f && fread(slots,1,sizeof slots,f)==sizeof slots);
    fclose(f);
    cab_catalog_t cat={0};
    assert(!cab_store_load(&cat,slots,sizeof slots-1));
    bool ok=cab_store_load(&cat,slots,sizeof slots);
    if(!strcmp(argv[2],"none")){assert(!ok && !cat.rows);return 0;}
    assert(ok && cat.count==9 && !strcmp(cat.revision,"2026-01-15"));
    const cab_record_t *r=cab_lookup(&cat,"R51");
    assert(r && r->icon==CI_BLIND && r->warning && r->issue && r->motor);
    assert(!strcmp(r->name,!strcmp(argv[2],"new")?"New blind":"Study shutter"));
    assert(!strcmp(r->address,"S7/O1") && !strcmp(r->breaker,"B2.1"));
    assert(cab_under(cab_lookup(&cat,"R52"),(cab_scope_t){CI_BREAKER,r->breaker}));
    if(!strcmp(argv[2],"new")){
        assert(r->voltage && !strcmp(r->voltage,"12 V") && !strcmp(r->supply,"PS1"));
    }else assert(!r->voltage && !r->supply);
    assert(cab_lookup(&cat,"R54")->address_only);
    assert(cab_lookup(&cat,"R55")->no_protection);
    assert(cab_lookup(&cat,"S7/O6")->spare);
    assert(!strcmp(cab_lookup(&cat,"B2.2")->meter,"M3"));
    const cab_record_t *in=cab_lookup(&cat,"S7/I1");
    assert(in && in->input && in->link_count==2 && !strcmp(in->links[1],"R52"));
    assert(cab_rank(in,"study") && cab_rank(r,"s7o1")==2);
    cab_store_release(&cat);
    assert(!cat.rows);
    return 0;
}

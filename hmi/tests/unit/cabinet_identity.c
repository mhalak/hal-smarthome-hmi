#include "cabinet_identity.h"
#include <assert.h>

uint32_t identity_test(void)
{
    assert(cab_relay_number("R301")==301 && cab_relay_number("R65535")==65535);
    const char *bad[]={"R65536","R999999999999999","R01","R-1","R1x","B9.1",NULL};
    for(size_t i=0;i<sizeof bad/sizeof bad[0];++i)assert(!cab_relay_number(bad[i]));
    cab_record_t records[5]={0};
    const char *ids[]={"R78","R80","R79","R76","R77"};
    const char *addresses[]={"S6/O14","S6/O16","S6/O15","S6/O12","S6/O13"};
    for(unsigned i=0;i<5;i++){records[i].relay=ids[i];records[i].address=addresses[i];}
    cab_catalog_t catalog={"test",records,5,NULL,0};
    uint16_t order[CAB_MAX_RECORDS];
    uint32_t map=0;
    assert(cab_map_identity(&catalog,order,&map)&&map==0xd02f735fu);
    records[0].relay=ids[1];
    assert(!cab_map_identity(&catalog,order,&map));
    return map;
}

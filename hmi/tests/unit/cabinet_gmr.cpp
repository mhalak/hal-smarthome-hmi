#include "gmr.h"
#include "gmr_cabinet.h"
#include "../../firmware/components/communication/src/cabinet_wire.h"
#include <cassert>
#include <cstring>
extern "C" uint32_t identity_test(void);

struct Expected { const char *name; uint16_t address, words; };
#include "example.inc"

int main()
{
    const uint32_t map=identity_test();

    auto *small=gmr_create(31);
    assert(!gmr_cabinet_start(small,17,0));
    gmr_versions_t version{};
    assert(gmr_versions(small,&version)==GMR_OK && !version.count);
    gmr_destroy(small);
    auto *conflict=gmr_create(64);
    gmr_descriptor_t collision{};
    std::strcpy(collision.name,"existing.word");
    std::strcpy(collision.owner,"test");
    std::strcpy(collision.group,"test");
    collision.type=GMR_BOOL;
    collision.read_mask=GMR_LOCAL;
    collision.modbus_mapped=true;
    collision.modbus_address=2039;
    collision.modbus_words=1;
    gmr_handle_t occupied;
    assert(gmr_register(conflict,&collision,&occupied)==GMR_OK);
    assert(!gmr_cabinet_start(conflict,17,0));
    assert(gmr_versions(conflict,&version)==GMR_OK && version.count==1);
    gmr_destroy(conflict);
    auto *r=gmr_create(128);
    assert(gmr_cabinet_start(r,17,0));
    assert(gmr_versions(r,&version)==GMR_OK && version.count==32);
    for(auto &f: fields){
        gmr_handle_t h=0;
        gmr_descriptor_t d{};
        assert(gmr_find(r,GMR_LOCAL,f.name,&h)==GMR_OK);
        assert(gmr_describe(r,GMR_LOCAL,h,&d)==GMR_OK);
        assert(d.modbus_address==f.address && d.modbus_words==f.words && d.modbus_mapped);
        gmr_sample_t v{};
        v.type=GMR_U32;v.quality=GMR_VALID;
        assert(gmr_write(r,GMR_TRANSPORT,h,&v)==GMR_DENIED);
    }
    uint16_t view[20]{},reply[20]{};
    assert(gmr_cabinet_view(r,view) && !view[1]);
    gmr_cabinet_view_t v{};
    v.flags=1; v.map_id=map;
    std::memcpy(v.ids,example_view+10,sizeof v.ids);
    // Initial inactive revision is 1. Changes in selection advance to the fixture revision.
    for(unsigned i=2;i<=152;i++){
        v.ids[0]=i%2 ? 80:78;
        assert(gmr_cabinet_publish(&v,i));
    }
    assert(gmr_cabinet_publish(&v,101240));
    assert(gmr_cabinet_view(r,view) && !std::memcmp(view,example_view,sizeof view));
    auto bad=[&](unsigned i,uint16_t value){
        std::memcpy(reply,example_feedback,sizeof reply);
        reply[i]=value;
        assert(!gmr_cabinet_feedback(r,reply,101320));
    };
    bad(1,18);bad(3,151);bad(5,1);bad(7,123);bad(8,1);bad(8,13);
    bad(9,0x803b);bad(9,0x3f);bad(11,5000);bad(13,10);bad(19,1);
    uint8_t wire[CABINET_BYTES]{};
    cabinet_pack(wire,example_view);
    assert(sizeof wire==40 && !wire[0] && wire[1]==1 && wire[21]==78);
    cabinet_pack(wire,example_feedback);
    assert(!cabinet_receive(r,wire,39,false,true,101320));
    assert(!cabinet_receive(r,wire,41,false,true,101320));
    assert(!cabinet_receive(r,wire,40,true,true,101320));
    assert(!cabinet_receive(r,wire,40,false,false,101320));
    assert(cabinet_receive(r,wire,40,false,true,101320));
    assert(!gmr_cabinet_feedback(r,example_feedback,101321));
    gmr_cabinet_output_t out{};
    assert(gmr_cabinet_sample(101320,&out));
    assert(out.flags==v.flags && out.session==17 && out.revision==152 && out.map_id==v.map_id);
    assert(out.on==9 && out.valid==59 && out.age_ms[0]==200 && out.age_ms[3]==200);
    // Publishing the same screen must not refresh old relay values.
    assert(gmr_cabinet_publish(&v,101739));
    assert(gmr_cabinet_view(r,view) && view[7]==example_view[7] && view[9]==example_view[9]);
    assert(gmr_cabinet_publish(&v,101740));
    assert(gmr_cabinet_view(r,view) && view[5]==152 && view[9]==example_view[9]+500);
    assert(gmr_cabinet_sample(101741,&out) && out.age_ms[0]==621);
    assert(gmr_cabinet_sample(106119,&out)&&out.on==9 && out.valid==9);
    assert(gmr_cabinet_sample(106120,&out)&&!out.valid && !out.on);
    assert(gmr_cabinet_publish(&v,106220));
    assert(gmr_cabinet_view(r,view));
    std::memcpy(reply,example_feedback,sizeof reply);
    std::memcpy(reply,view+2,8*sizeof(uint16_t));
    v.ids[3]=0;
    assert(gmr_cabinet_publish(&v,106230));
    assert(!gmr_cabinet_feedback(r,reply,106240));
    assert(gmr_cabinet_view(r,view) && !view[13] && view[5]==153);
    gmr_cabinet_display(false,106241);
    assert(gmr_cabinet_publish(&v,106242));
    assert(gmr_cabinet_view(r,view) && !view[1] && !view[10]);
    gmr_cabinet_display(true,106243);
    assert(gmr_cabinet_view(r,view) && !view[1]);
    assert(gmr_cabinet_publish(&v,106244));
    assert(gmr_cabinet_view(r,view) && view[1]==1 && view[10]==78);
    assert(!gmr_cabinet_feedback(r,reply,106245));
    v={};
    assert(gmr_cabinet_publish(&v,106250));
    assert(gmr_cabinet_view(r,view)&&!view[1]&&!view[10]);
    assert(!gmr_cabinet_feedback(r,reply,106260));
    gmr_cabinet_disconnect(r,106249);
    assert(gmr_cabinet_view(r,view) && view[3]!=17);
    v.flags=GMR_CABINET_ACTIVE|GMR_CABINET_EXPANDED;
    v.ids[9]=301;v.map_id=map;
    assert(gmr_cabinet_publish(&v,106300));
    assert(gmr_cabinet_view(r,view) && view[19]==301 && view[1]==3);
    const uint16_t old_revision=view[5];
    ++v.filter_revision;
    assert(gmr_cabinet_publish(&v,106301));
    assert(gmr_cabinet_view(r,view) && view[5]!=old_revision);
    const uint16_t session=view[3];
    ++v.map_id;
    assert(gmr_cabinet_publish(&v,106302));
    assert(gmr_cabinet_view(r,view) && view[3]!=session && !view[8] && !view[9]);
    v.flags=GMR_CABINET_POPUP;
    assert(!gmr_cabinet_publish(&v,106303));
    v.flags=GMR_CABINET_ACTIVE|GMR_CABINET_POPUP;
    assert(!gmr_cabinet_publish(&v,106303));
    v.ids[0]=301;
    assert(gmr_cabinet_publish(&v,106304));
    assert(gmr_cabinet_view(r,view) && view[10]==301 && view[19]==301);
    gmr_destroy(r);
}

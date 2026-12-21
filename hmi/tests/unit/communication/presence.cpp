#include "communication_presence.h"
#include "display_policy.h"
#include "display_touch_gate.h"
#include <cassert>
#include <cstring>
#include <initializer_list>

int main(int argc, char **argv)
{
    energy_update_scratch_t scratch{};
    PresenceValue occupied=PresenceValue::Unknown;
    auto parse=[&](const char *s){
        return presence_parse((const uint8_t *)s,strlen(s),&scratch,&occupied);
    };
    assert(argc == 4);
    assert(!strcmp(PRESENCE_TOPIC,"hmi/display/presence/test_zone"));
    assert(parse(argv[1]) && occupied==PresenceValue::Occupied);
    assert(parse(argv[2]) && occupied==PresenceValue::Vacant);
    assert(parse(argv[3]) && occupied==PresenceValue::Unknown);
    assert(parse(R"( { "occupied" : false , "v": 1 } )") && occupied==PresenceValue::Vacant);
    for(const char *s:{"","{}",R"({"v":1})",R"({"occupied":true})",
        R"({"v":1,"occupied":1})",R"({"v":1,"occupied":"unknown"})",
        R"({"v":1,"occupied":"false"})",R"({"v":2,"occupied":true})",
        R"({"v":1,"occupied":true,"occupied":false})",R"({"v":1,"occupied":true,"x":1})",
        R"({"v":1,"occupied":true}x)"})assert(!parse(s));
    auto lit=[&](uint64_t t,bool alarm=false){
        return display_auto_light(gmr_presence_read(t),t,alarm);
    };
    assert(lit(0) && lit(999999)); // no producer
    gmr_presence_store(false,1000000);
    for(unsigned i=1;i<4;i++)gmr_presence_store(false,1000000+i*15000);
    assert(lit(1059999) && !lit(1060000));
    assert(lit(1060001,true) && !lit(1060002));
    gmr_presence_invalidate();
    assert(lit(1060003)); // loss wakes even a dark room
    gmr_presence_store(false,1060004);
    assert(lit(1060005)); // vacancy must be confirmed again
    gmr_presence_store(true,1060006);
    assert(lit(1060006));
    gmr_presence_store(false,1060007);
    assert(!gmr_presence_read(1105007).known && lit(1130000));
    gmr_presence_store(false,1130000);
    assert(lit(1130000) && !gmr_presence_read(1129999).known);
    gmr_presence_store(false,1160000);
    gmr_presence_store(false,1190000);
    assert(!lit(1190000));
    gmr_presence_store(true,1190001);
    gmr_presence_store(false,1190002);
    assert(lit(1190100)); // motion pulse between two GUI ticks
    gmr_presence_store(false,1220002);
    gmr_presence_store(false,1250002);
    assert(!lit(1295001) && lit(1295002)); // stale while dark
    gmr_presence_store(false,1295003);
    assert(lit(1295003));
    gmr_presence_store(false,1325003);
    gmr_presence_store(false,1355003);
    assert(!lit(1355003));
    gmr_presence_invalidate();
    gmr_presence_store(false,1355004); // invalidate and recover between GUI ticks
    assert(lit(1355004) && lit(1355003));
    display_touch_gate_t gate{};
    assert(!display_touch_active(&gate,0));
    assert(display_consume_touch(&gate,true,true,50));
    assert(display_touch_active(&gate,51));
    assert(display_consume_touch(&gate,false,true,5050)); // long hold, now lit
    assert(display_consume_touch(&gate,false,false,5060));
    assert(!display_consume_touch(&gate,false,true,5100));
    assert(!display_consume_touch(&gate,false,false,5200));
    assert(display_touch_active(&gate,305099));
    assert(!display_touch_active(&gate,305100));
}

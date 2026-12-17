#include "communication_water.h"
#include "communication_mqtt_session.h"
#include <cassert>
#include <cstring>
#include <string>
int main(){
    const std::string base=R"({"v":1,"flow_lpm":0.0,"total_m3":1.234,"today_m3":null,"month_m3":null,"year_m3":null,"mechroom_leak":)";
    comm_mqtt_session_t s{};
    comm_mqtt_session_begin(&s);
    const auto json=base+"false}";
    comm_mqtt_message_t m{};
    auto p=(const uint8_t*)json.data();
    assert(comm_mqtt_session_fragment(&s,WATER_TOPIC,strlen(WATER_TOPIC),p,29,0,json.size(),false,&m)==COMM_MQTT_FRAG_NEED_MORE);
    assert(comm_mqtt_session_fragment(&s,nullptr,0,p+29,json.size()-29,29,json.size(),false,&m)==COMM_MQTT_FRAG_MESSAGE);
    energy_update_scratch_t scratch{};
    gmr_water_t w{};
    assert(water_parse(m.payload,m.length,&scratch,&w));
    assert(w.valid==3 && w.flow_lpm==0 && w.total_m3==1.234 && w.leak==GMR_WATER_DRY);
    gmr_water_store(&w,100);
    assert(gmr_water_read(30099).leak==GMR_WATER_DRY);
    assert(gmr_water_read(30100).state==GMR_WATER_STALE && !gmr_water_read(30100).valid && !gmr_water_read(30100).leak);
    auto parse=[&](std::string str){return water_parse((const uint8_t*)str.data(),str.size(),&scratch,&w);};
    assert(parse(base+"true}") && w.leak==GMR_WATER_WET);
    assert(parse(base+"null}") && !w.leak);
    assert(parse(R"({"v":1,"flow_lpm":null,"total_m3":0,"today_m3":0.25,"month_m3":2,"year_m3":3,"mechroom_leak":false})"));
    assert(w.valid==30 && w.today_m3==0.25 && w.year_m3==3 && w.month_m3==2);
    for(auto tail:{"0}","1}","false}x","false,\"v\":1}","\"false\"}"}) assert(!parse(base+tail));
    assert(!parse(std::string(json).replace(5,1,"2")));
    assert(!parse(std::string(json).replace(json.find("0.0"),3,"-1")));
    assert(!parse("{}"));
    assert(parse(base+"false,\"main_valve_relay\":\"off\"}") && w.leak==GMR_WATER_DRY && w.valid==3);
    assert(w.relay==GMR_RELAY_OFF);
    assert(parse(base+"true,\"main_valve_relay\":\"on\"}") && w.relay==GMR_RELAY_ON && w.leak==GMR_WATER_WET);
    gmr_water_store(&w,100);
    assert(gmr_water_read(30100).relay==GMR_RELAY_UNKNOWN);
    for(auto val:{"null","false","\"unavailable\"","\"open\""})
        assert(parse(base+"false,\"main_valve_relay\":"+val+"}") && w.relay==GMR_RELAY_UNKNOWN);
    assert(parse(base+"null,\"leak\":false}") && w.leak==GMR_WATER_UNKNOWN);
    assert(!parse(base+"null,\"mechroom_leak\":false}"));
    assert(!parse(base+"false,\"extra\":1,\"extra\":2}"));
    assert(parse(base+"false,\"main_valve_position\":\"closed\"}") && w.position==GMR_VALVE_CLOSED);
    gmr_water_store(&w,100);
    assert(gmr_water_read(30100).position==GMR_VALVE_UNKNOWN);
    assert(parse(base+"false,\"main_valve_position\":\"open\"}") && w.position==GMR_VALVE_OPEN);
    assert(parse(json) && w.position==GMR_VALVE_UNKNOWN);
    for(auto val:{"null","false","\"off\"","\"closing\""})
        assert(parse(base+"false,\"main_valve_position\":"+val+"}") && w.position==GMR_VALVE_UNKNOWN);
    gmr_water_store(nullptr,30101);
    assert(!gmr_water_read(30102).valid && !gmr_water_read(30102).leak);
}

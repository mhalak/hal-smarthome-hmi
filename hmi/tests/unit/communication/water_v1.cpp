#include "communication_water.h"
#include "communication_mqtt_session.h"
#include <cassert>
#include <cstring>
#include <string>

static void check_meter_display_freshness()
{
    gmr_water_t meter{};
    meter.valid=GMR_WATER_FLOW|GMR_WATER_TOTAL;
    meter.flow_lpm=0;
    meter.total_m3=42;
    meter.leak=GMR_WATER_DRY;
    meter.group_leak=GMR_WATER_WET;
    meter.relay=GMR_RELAY_ON;
    meter.position=GMR_VALVE_OPEN;
    meter.protection=GMR_PROTECTION_ARMED;
    for(bool grouped : {false,true}){
        if(grouped)gmr_water_store_section(GMR_WATER_METER,&meter,0);
        else gmr_water_store(&meter,0);
        auto live=gmr_water_display_read(14999);
        assert(live.state==GMR_WATER_LIVE && live.relay==GMR_RELAY_ON && live.leak==GMR_WATER_DRY);
        for(unsigned t : {15000u,29999u,30000u,60000u}){
            const auto view=gmr_water_display_read(t);
            assert(view.state==GMR_WATER_HELD && view.received_ms==0);
            assert(view.valid==meter.valid && view.flow_lpm==0 && view.total_m3==42);
            assert(view.leak==GMR_WATER_UNKNOWN && view.group_leak==GMR_WATER_UNKNOWN);
            assert(view.relay==GMR_RELAY_UNKNOWN && view.position==GMR_VALVE_UNKNOWN);
            assert(view.protection==GMR_PROTECTION_UNKNOWN && !view.manual_session);
            assert(!gmr_water_control_fresh(&view,t) && !gmr_water_live_request(&view));
            const auto source=gmr_water_read(t);
            assert(t<30000 ? source.relay==GMR_RELAY_ON : !source.valid);
        }
        const auto expired=gmr_water_display_read(60001);
        assert(expired.state==GMR_WATER_STALE && !expired.valid && !expired.relay);
    }
    gmr_water_disconnect();
}

int main(){
    check_meter_display_freshness();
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
    const auto raw=gmr_water_read(15099);
    assert(gmr_water_control_fresh(&raw,15099) && !gmr_water_control_fresh(&raw,15100));
    assert(gmr_water_display_read(15099).state==GMR_WATER_LIVE);
    assert(gmr_water_display_read(15100).state==GMR_WATER_HELD);
    assert(gmr_water_display_read(30100).total_m3==1.234);
    gmr_water_store(&w,100);
    gmr_water_disconnect();
    assert(gmr_water_read(101).state!=GMR_WATER_LIVE);
    const auto held=gmr_water_display_read(101);
    assert(held.state==GMR_WATER_HELD && held.received_ms==100 && held.valid==3);
    assert(!held.leak && !held.relay && !held.position);
    gmr_water_disconnect();
    assert(gmr_water_display_read(60100).total_m3==1.234);
    assert(gmr_water_display_read(60101).state==GMR_WATER_STALE && !gmr_water_display_read(60101).valid);
    assert(!gmr_water_display_read(99).valid);
    gmr_water_store(&w,60200);
    assert(gmr_water_display_read(60201).state==GMR_WATER_LIVE);
    gmr_water_store(nullptr,60202);
    assert(gmr_water_display_read(60203).state==GMR_WATER_INVALID && !gmr_water_display_read(60203).valid);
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
    assert(parse(json) && w.filters[0].enabled==0);
    assert(parse(base+R"(true,"filter1_volume_pct":0,"filter1_age_pct":null,"filter2_age_pct":94.9,"filter3_volume_pct":105,"main_valve_relay":"off"})"));
    assert(w.filters[0].enabled==3 && w.filters[0].valid==GMR_FILTER_VOLUME && w.filters[0].volume_pct==0);
    assert(w.filters[1].enabled==GMR_FILTER_AGE && w.filters[1].age_pct==94.9);
    assert(w.filters[2].valid==GMR_FILTER_VOLUME && w.filters[2].volume_pct==105);
    assert(w.leak==GMR_WATER_WET && w.relay==GMR_RELAY_OFF && w.valid==3);
    gmr_water_store(&w,100);
    assert(gmr_water_read(30099).filters[2].volume_pct==105);
    assert(!gmr_water_read(30100).filters[2].valid);
    for(auto invalid:{"-1","null","true","1e999","\"80\""}){
        assert(parse(base+"true,\"filter2_volume_pct\":"+invalid+",\"filter2_age_pct\":95}"));
        assert(w.filters[1].enabled==3 && w.filters[1].valid==GMR_FILTER_AGE);
        assert(w.leak==GMR_WATER_WET && !w.filters[2].valid);
    }
    assert(!parse(base+R"(false,"filter1_age_pct":0,"filter1_age_pct":100})"));
    assert(parse(base+R"(false,"filter1_volume_l":0,"filter1_age_days":0,"filter2_volume_l":1234.5,"filter2_age_days":182,"filter2_age_pct":101.67,"filter3_age_days":42,"filter3_volume_l":null})"));
    assert(w.filters[0].valid==(GMR_FILTER_LITRES|GMR_FILTER_DAYS) && !w.filters[0].enabled);
    assert(w.filters[0].volume_l==0 && w.filters[0].age_days==0);
    assert(w.filters[1].volume_l==1234.5 && w.filters[1].age_days==182);
    assert(w.filters[1].enabled==GMR_FILTER_AGE && w.filters[1].age_pct==101.67);
    assert(w.filters[2].valid==GMR_FILTER_DAYS && w.filters[2].age_days==42);
    gmr_water_store(&w,0);
    assert(gmr_water_read(29999).filters[1].age_days==182 && !gmr_water_read(30000).filters[1].valid);
    for(auto invalid:{"-1","null","true","1e999","\"80\""}){
        assert(parse(base+"true,\"filter1_volume_l\":"+invalid+",\"filter1_age_days\":1.5}"));
        assert(!w.filters[0].valid && w.leak==GMR_WATER_WET);
    }
    assert(parse(base+R"(true,"filter1_model":"TEST-123","filter1_capacity_l":25000,"filter1_lifetime_days":150,"filter1_price_cents":2399,"filter1_due_date":"2028-02-29","filter2_volume_pct":null,"filter3_model":"C9"})"));
    const auto &spec=w.filters[0];
    assert(!strcmp(spec.model,"TEST-123") && !strcmp(spec.due_date,"2028-02-29"));
    assert(spec.capacity_l==25000 && spec.lifetime_days==150 && spec.price_cents==2399);
    assert(spec.valid==(GMR_FILTER_CAPACITY|GMR_FILTER_LIFETIME|GMR_FILTER_PRICE));
    assert(!w.filters[1].valid && !strcmp(w.filters[2].model,"C9"));
    gmr_water_store(&w,0);
    assert(!gmr_water_read(30000).filters[0].model[0]);
    assert(parse(base+R"(true,"filter1_model":"FOO\nBAR","filter1_capacity_l":0,"filter1_lifetime_days":1.5,"filter1_price_cents":-1,"filter1_due_date":"2027-02-29","filter2_model":"AAAAAAAAAAAAAAAAAAAAAAAA","filter3_due_date":null})"));
    assert(w.leak==GMR_WATER_WET && !spec.valid && !spec.model[0] && !spec.due_date[0]);
    assert(!w.filters[1].model[0] && !w.filters[2].due_date[0]);
    assert(parse(base+R"(false,"filter1_age_pct":101.67})"));
    assert(w.filters[0].valid==GMR_FILTER_AGE);
    assert(!w.softener.valid && !w.softener.enabled && !w.softener.holiday);
    const auto full=base+R"(true,"softener_salt_pct":7,"softener_available_l":8000,"softener_flow_lpm":0.0,"softener_regen_days":1,"softener_regen_pct":0,"softener_regen_enabled":false,"softener_holiday":true,"softener_salt_added_kg":0,"softener_refill_days":0,"filter2_volume_l":4.5})";
    assert(parse(full) && w.leak==GMR_WATER_WET && w.filters[1].volume_l==4.5);
    const auto &soft=w.softener;
    assert(soft.valid==127 && soft.salt_pct==7 && soft.available_l==8000 && !soft.flow_lpm);
    assert(soft.regen_days==1 && !soft.regen_pct && !soft.added_kg && !soft.refill_days);
    assert(soft.enabled==GMR_SOFT_OFF && soft.holiday==GMR_SOFT_ON);
    gmr_water_store(&w,0);
    assert(gmr_water_read(29999).softener.valid==127);
    assert(!gmr_water_read(30000).softener.valid && !gmr_water_read(30000).softener.enabled);
    assert(parse(base+R"(false,"softener_salt_pct":0,"softener_regen_pct":100,"softener_regen_enabled":null,"softener_holiday":0})"));
    assert(soft.valid==(GMR_SOFT_SALT|GMR_SOFT_PROGRESS) && !soft.enabled && !soft.holiday);
    for(auto invalid:{"-1","null","true","101","1e999","\"80\""}) {
        assert(parse(base+"true,\"softener_salt_pct\":"+invalid+",\"softener_regen_pct\":"+invalid+",\"softener_refill_days\":0.5}"));
        assert(!soft.valid && w.leak==GMR_WATER_WET);
    }
    assert(parse(base+R"(false,"softener_salt_pct":null,"softener_salt_added_kg":0})"));
    assert(soft.valid==GMR_SOFT_ADDED && !soft.added_kg);
    assert(parse(base+R"(false,"main_valve_relay":"off","main_valve_lock":"locked","main_valve_leak":true,"softener_state":"offline"})"));
    assert(!w.protection && w.group_leak==GMR_WATER_WET && soft.status==GMR_SOFT_OFFLINE);
    gmr_water_store(&w,0);
    const auto old=gmr_water_display_read(15000);
    assert(!old.protection && !old.softener.status && !old.group_leak);
    assert(parse(base+R"(false,"main_valve_lock":"unlocked","main_valve_leak":false,"softener_state":"regenerating"})"));
    assert(!w.protection && w.group_leak==GMR_WATER_DRY && soft.status==GMR_SOFT_REGENERATING);
    assert(parse(base+R"(true,"main_valve_lock":"pending","softener_state":"holiday"})"));
    assert(!w.protection && soft.status==GMR_SOFT_HOLIDAY);
    assert(parse(base+R"(true,"main_valve_lock":"fault","softener_state":"fault"})"));
    assert(!w.protection && soft.status==GMR_SOFT_FAULT);
    assert(parse(base+R"(false,"main_valve_protection":"armed","main_valve_latched":false,"softener_state":"online"})"));
    assert(soft.status==GMR_SOFT_ONLINE);
    assert(w.protection==GMR_PROTECTION_ARMED);
    gmr_water_store(&w,500);
    const auto held_protection=gmr_water_display_read(15500);
    assert(!held_protection.protection);
    assert(parse(base+R"(false,"main_valve_protection":"disarmed","main_valve_lock":"locked"})"));
    assert(w.protection==GMR_PROTECTION_DISARMED);
    assert(w.gateway.ready==GMR_GUARD_UNKNOWN && !gmr_water_can_stop(&w));
    assert(parse(base+R"(false,"main_valve_gateway_ready":true,"main_valve_gateway_locked":true,"main_valve_gateway_lock_pending":false,"main_valve_open_pending":false,"main_valve_open_permitted":true,"main_valve_hmi_open_permitted":true})"));
    assert(w.gateway.ready==GMR_GUARD_YES && w.gateway.locked==GMR_GUARD_YES);
    assert(w.gateway.lock_pending==GMR_GUARD_NO && w.gateway.open_pending==GMR_GUARD_NO);
    assert(w.gateway.open_permitted==GMR_GUARD_YES && w.gateway.hmi_open_permitted==GMR_GUARD_YES);
    gmr_water_store(&w,5000);
    const auto expired=gmr_water_display_read(20000);
    assert(!expired.gateway.ready && !expired.gateway.open_permitted && !expired.gateway.hmi_open_permitted);
    assert(parse(base+R"(true,"main_valve_gateway_ready":"true","main_valve_gateway_locked":0,"main_valve_open_pending":null})"));
    assert(w.leak==GMR_WATER_WET && !w.gateway.ready && !w.gateway.locked);
    assert(!w.gateway.lock_pending && !w.gateway.open_pending && !w.gateway.open_permitted);
    assert(parse(base+R"(false,"main_valve_protection":"armed","main_valve_relay":"off","main_valve_lock":null})"));
    assert(w.protection==GMR_PROTECTION_ARMED && w.relay==GMR_RELAY_OFF);
    assert(parse(base+R"(false,"main_valve_protection":"armed","main_valve_lock":"unlocked","main_valve_latched":false})"));
    assert(w.protection==GMR_PROTECTION_ARMED);
    assert(parse(json) && !w.protection);
    for(auto invalid:{"true","null","1","\"locked\"","\"armed!\""}){
        assert(parse(base+"true,\"main_valve_protection\":"+invalid+"}"));
        assert(!w.protection && w.leak==GMR_WATER_WET);
    }
    assert(parse(base+R"(true,"main_valve_lock":"armed","softener_state":1,"main_valve_leak":null})"));
    assert(!soft.status && !w.group_leak && w.leak==GMR_WATER_WET);
    assert(parse(json) && !soft.status);
    // A fresh equivalent update continues the same hold. A gap, even if
    // the GUI never sampled it, requires a new hold after recovery.
    gmr_water_t manual{};
    manual.relay=GMR_RELAY_ON;
    manual.protection=GMR_PROTECTION_DISARMED;
    manual.gateway.ready=GMR_GUARD_YES;
    manual.gateway.lock_pending=manual.gateway.open_pending=GMR_GUARD_NO;
    manual.gateway.locked=manual.gateway.open_permitted=GMR_GUARD_NO;
    manual.manual_session=0xffffffff;
    gmr_water_store(&manual,100000);
    const auto first=gmr_water_read(100000).manual_session;
    assert(first && first!=manual.manual_session);
    gmr_water_store(&manual,114999);
    assert(gmr_water_read(114999).manual_session==first);
    assert(!gmr_water_display_read(129999).manual_session);
    gmr_water_store(&manual,129999);
    const auto second=gmr_water_read(129999).manual_session;
    assert(second && second!=first);
    gmr_water_disconnect();
    gmr_water_store(&manual,130000);
    const auto third=gmr_water_read(130000).manual_session;
    assert(third && third!=second);
    manual.gateway.ready=GMR_GUARD_NO;
    gmr_water_store(&manual,130001);
    assert(!gmr_water_read(130001).manual_session);
    manual.gateway.ready=GMR_GUARD_YES;
    gmr_water_store(&manual,130002);
    assert(gmr_water_read(130002).manual_session!=third);
    gmr_water_store(nullptr,30101);
    assert(!gmr_water_read(30102).valid && !gmr_water_read(30102).leak);
}

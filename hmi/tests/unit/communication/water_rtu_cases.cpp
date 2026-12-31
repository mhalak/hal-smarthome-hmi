#include "communication_adapter.h"
#include "communication_gmr.h"
#include "communication_rtu.h"
#include "gmr_management.h"
#include "gmr_water.h"
#include <cassert>
#include <cstring>

int run_water_rtu_cases()
{
    auto m=*comm_production_mapping();
    m.rtu_slave_address=17;
    m.rtu_bank_base=1000;
    auto registry=gmr_create(32);
    assert(comm_gmr_bootstrap_energy(registry)==GMR_OK);
    smarthome::CommunicationAdapter a;
    comm_config_t cfg={COMM_TRANSPORT_MODBUS_RTU,&m,30000,registry};
    uint64_t now=10;
    auto send=[&](unsigned base,const uint16_t *w,unsigned count,bool corrupt=false){
        uint8_t f[256]={17,16,static_cast<uint8_t>(base>>8),static_cast<uint8_t>(base),0,
            static_cast<uint8_t>(count),static_cast<uint8_t>(2*count)}, reply[32]={};
        for(unsigned i=0;i<count;++i){ f[7+2*i]=w[i]>>8; f[8+2*i]=w[i]; }
        const unsigned n=7+2*count;
        const auto crc=smarthome::detail::modbus_crc16(f,n);
        f[n]=(uint8_t)(crc^corrupt); f[n+1]=crc>>8;
        auto out=a.on_rtu_frame(now,f,n+2,reply,sizeof reply);
        if(corrupt){assert(!out);return -1;}
        if(out==8){assert(!memcmp(f,reply,6));return 0;}
        assert(out==5 && reply[1]==0x90);
        return (int)reply[2];
    };
    uint16_t meter[18]={65535,0x3fb,0,0,1,1,0,112,0,350,0,991,0,1,0,1,1,65535};
    assert(a.start(cfg,now)==COMM_OK);
    assert(send(3000,meter,18)==2); // generic mapping stays unchanged
    assert(a.stop(now));
    assert(a.set_rtu_directory_base(3000)==COMM_OK);
    assert(a.start_live_rtu(cfg,now)==COMM_ERR_SETTING);
    assert(a.set_rtu_directory_base(-1)==COMM_OK);
    m.rtu_bank_base=3000;
    assert(a.start_live_rtu(cfg,now)==COMM_ERR_SETTING);
    m.rtu_bank_base=1000;
    gmr_water_t prior{};
    prior.leak=GMR_WATER_DRY;
    gmr_water_store(&prior,now);
    assert(gmr_water_read(now).state==GMR_WATER_LIVE);
    assert(a.start_live_rtu(cfg,now)==COMM_OK);
    assert(gmr_water_read(now).state==GMR_WATER_INVALID);
    assert(gmr_water_display_read(now).leak==GMR_WATER_UNKNOWN);
    assert(send(3000,meter,18,true)==-1);
    assert(send(3000,meter,17)!=0 && send(3001,meter,17)!=0);
    assert(send(3000,meter,18)==0);
    auto s=gmr_water_display_read(now);
    assert(s.state==GMR_WATER_LIVE && s.valid==27 && s.flow_lpm==0 && s.total_m3==65.537);
    assert(s.today_m3==0 && s.month_m3==0.35 && s.year_m3==0.991);
    assert(s.leak==GMR_WATER_DRY && s.group_leak==GMR_WATER_WET);
    assert(s.relay==GMR_RELAY_ON && s.position==GMR_VALVE_CLOSED && s.protection==GMR_PROTECTION_ARMED);
    assert(!gmr_water_can_stop(&s) && !gmr_water_live_request(&s) && !gmr_water_manual_on(&s));
    assert(!a.source_alive(now)); // unrelated Water traffic cannot renew Energy
    assert(send(3000,meter,18)==3);
    meter[0]=meter[17]=65534;
    assert(send(3000,meter,18)==3);
    meter[0]=meter[17]=1;
    auto reject=[&](unsigned i,uint16_t bad){
        const auto old=meter[i];meter[i]=bad;
        assert(send(3000,meter,18)==3 && gmr_water_read(now).revision==s.revision);
        meter[i]=old;
    };
    reject(17,2);reject(1,0x400);reject(12,2);reject(13,2);reject(14,2);reject(15,2);reject(16,2);
    meter[1]=0x41;
    meter[3]=123;
    assert(send(3000,meter,18)==0); // serial wrap, ignore invalid payload
    s=gmr_water_read(now);
    assert(s.valid==1 && s.flow_lpm==1.23 && s.leak==GMR_WATER_UNKNOWN && s.group_leak==GMR_WATER_UNKNOWN);
    assert(s.relay==GMR_RELAY_ON && s.position==GMR_VALVE_UNKNOWN && s.protection==GMR_PROTECTION_UNKNOWN);

    now=10010;
    uint16_t filters[27]={1,0x80f,1,4,0,90,0,125,0,1017};filters[25]=777;filters[26]=1;
    assert(send(3100,filters,27)==0);
    assert(send(3100,filters,27)==3);
    s=gmr_water_read(now);
    assert(s.received_ms==10 && s.filters[0].volume_l==65540 && s.filters[0].age_days==90);
    assert(s.filters[0].age_pct==101.7 && s.filters[0].volume_pct==12.5);
    assert(s.filters[0].valid==15 && !s.filters[1].valid && s.filters[2].age_pct==77.7);
    now=20010;
    uint16_t soft[17]={1,511,999,0,12,0,45,0,91,1000,1,0,0,123,0,5,1};
    assert(send(3200,soft,17)==0);
    s=gmr_water_read(now);
    assert(s.softener.valid==127 && s.softener.status==GMR_SOFT_NO_STATUS);
    assert(s.softener.salt_pct==99.9 && s.softener.available_l==1.2 && s.softener.flow_lpm==0.45);
    assert(s.softener.regen_days==9.1 && s.softener.regen_pct==100 && s.softener.added_kg==1.23);
    assert(s.softener.refill_days==5 && s.softener.enabled==GMR_SOFT_ON && s.softener.holiday==GMR_SOFT_OFF);
    soft[0]=soft[16]=2;
    soft[2]=1001; assert(send(3200,soft,17)==3); soft[2]=999;
    soft[10]=2; assert(send(3200,soft,17)==3);
    assert(gmr_water_read(now).revision==s.revision);
    auto pack=[](uint16_t *dst,const char *src){
        for(size_t i=0;src[i];i++)dst[i/2]|=uint16_t(src[i])<<((i%2)?0:8);
    };
    uint16_t details[58]={1,0x801f};
    pack(details+2,"SAMPLE-1");
    pack(details+10,"2028-02-29");
    details[16]=10000; details[17]=180; details[19]=999; details[56]=4; details[57]=1;
    assert(send(3300,details,58)==0);
    s=gmr_water_read(now);
    assert(!strcmp(s.filters[0].model,"SAMPLE-1") && !strcmp(s.filters[0].due_date,"2028-02-29"));
    assert(s.filters[0].capacity_l==10000 && s.filters[0].lifetime_days==180 && s.filters[0].price_cents==999);
    assert(s.filters[0].age_pct==101.7 && s.softener.status==GMR_SOFT_HOLIDAY && s.softener.valid==127);
    details[0]=details[57]=2; details[14]=0x3330;
    assert(send(3300,details,58)==3);
    uint16_t log[45]={1,3};
    pack(log+2,"1I202606161200"); pack(log+9,"S+202606101225"); log[44]=1;
    assert(send(3400,log,45)==0);
    s=gmr_water_display_read(now);
    assert(s.state==GMR_WATER_HELD && s.received_ms==10 && s.relay==GMR_RELAY_UNKNOWN);
    assert(s.softener.status==GMR_SOFT_HOLIDAY && s.filters[0].age_days==90);
    assert(s.history.valid && s.history.count==2 && !strcmp(s.history.rows[1],"S+202606101225"));
    log[0]=log[44]=2; log[1]=5; assert(send(3400,log,45)==3);
    log[1]=3; log[2]=0x3452; assert(send(3400,log,45)==3);
    log[2]=0x3152; log[8]=0x3939; assert(send(3400,log,45)==3);
    assert(gmr_water_read(now).revision==s.revision);
    now=30010;
    auto partial=gmr_water_display_read(now);
    assert(partial.revision!=s.revision && !gmr_water_read(now).valid);
    assert(partial.state==GMR_WATER_HELD && partial.valid==GMR_WATER_FLOW && partial.flow_lpm==1.23);
    assert(partial.relay==GMR_RELAY_UNKNOWN && partial.history.valid);
    assert(partial.filters[0].valid && partial.softener.valid);
    assert(gmr_water_read(40010).filters[0].valid==112 && gmr_water_read(40010).history.valid);
    auto held=gmr_water_display_read(50010);
    assert(held.state==GMR_WATER_HELD && !held.history.valid && !held.softener.valid && !held.filters[0].valid);
    now=60010;
    filters[0]=filters[26]=2;
    assert(send(3100,filters,27)==0);
    assert(gmr_water_display_read(now).state==GMR_WATER_HELD);
    now++;
    auto offline=gmr_water_display_read(now);
    assert(offline.state==GMR_WATER_STALE && !offline.valid && offline.filters[0].age_days==90);
    meter[0]=meter[17]=1;
    assert(send(3000,meter,18)==0);
    const auto recovered=gmr_water_display_read(now);
    assert(recovered.state==GMR_WATER_LIVE && recovered.received_ms==now && recovered.relay==GMR_RELAY_ON);
    assert(!gmr_water_read(now).softener.valid && !gmr_water_read(now).history.valid);
    assert(a.stop(now));
    assert(gmr_water_display_read(now).state!=GMR_WATER_LIVE);
    assert(a.start_live_rtu(cfg,now)==COMM_OK);
    assert(send(3100,filters,27)==0);
    const auto waiting=gmr_water_display_read(now);
    assert(waiting.state==GMR_WATER_WAITING && !waiting.valid && waiting.filters[0].age_days==90);
    assert(a.stop(now));
    gmr_destroy(registry);
    return 0;
}

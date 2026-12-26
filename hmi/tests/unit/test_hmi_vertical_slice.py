"""Software vertical slice: actual RTU/MQTT -> GMR -> Energy + Explorer."""
from pathlib import Path
import json, os, shlex, subprocess, tempfile, unittest
from test_communication_adapter import fixture_data, load_fixtures, FIXTURES, COMPONENT, GMR, TESTS

APP=GMR.parent/"application"

class VerticalSliceTests(unittest.TestCase):
    def test_both_transports_feed_real_consumers(self):
        source=r"""
#include "communication_adapter.h"
#include "communication_gmr.h"
#include "fixture_types.h"
#include "energy_gmr.h"
#include "energy_gmr_bench.h"
#include "gmr_explorer_model.h"
#include <cassert>
#include <cstring>
#include <cstdio>
#include <string>

using smarthome::CommunicationAdapter;

static uint16_t crc16(const uint8_t *d,size_t n)
{
    uint16_t c=0xffff;
    for(size_t i=0;i<n;i++){c^=d[i];for(int b=0;b<8;b++)c=(c&1)?uint16_t((c>>1)^0xa001):uint16_t(c>>1);}
    return c;
}
static size_t frame(const FxEntry &e,uint8_t slave,uint8_t *out)
{
    size_t n=0;
    out[n++]=slave;out[n++]=uint8_t(e.fc);out[n++]=uint8_t(e.address>>8);out[n++]=uint8_t(e.address);
    if(e.fc!=6){out[n++]=0;out[n++]=uint8_t(e.reg_count);out[n++]=uint8_t(2*e.reg_count);}
    for(int i=0;i<e.reg_count;i++){out[n++]=uint8_t(e.regs[i]>>8);out[n++]=uint8_t(e.regs[i]);}
    const auto c=crc16(out,n);out[n++]=uint8_t(c);out[n++]=uint8_t(c>>8);return n;
}
static energy_display_state_t state(comm_signal_state_t q)
{
    switch(q){
    case COMM_STATE_VALID:return ENERGY_DISPLAY_VALID;
    case COMM_STATE_STALE:return ENERGY_DISPLAY_STALE;
    case COMM_STATE_INVALID:return ENERGY_DISPLAY_INVALID;
    default:return ENERGY_DISPLAY_MISSING;
    }
}
static gmr_quality_t quality(comm_signal_state_t q)
{
    switch(q){
    case COMM_STATE_VALID:return GMR_VALID;
    case COMM_STATE_STALE:return GMR_STALE;
    case COMM_STATE_INVALID:return GMR_INVALID;
    default:return GMR_MISSING;
    }
}
static void run(const FxFixture &fx,comm_transport_t transport,const comm_mapping_t *m)
{
    auto *r=gmr_create(32);assert(r);
    assert(comm_gmr_register_mapping(r,m,1)==GMR_OK);
    CommunicationAdapter a;
    assert(a.start({transport,m,fx.heartbeat_timeout_ms,r},0)==COMM_OK);
    if(transport==COMM_TRANSPORT_MQTT)a.on_mqtt_connection(0,true);
    gmr_explorer_t explorer;gmr_explorer_init(&explorer);
    assert(gmr_explorer_query(&explorer,"energy",false));
    for(int i=0;i<fx.entry_count;i++){
        const auto &e=fx.entries[i];
        if(e.kind==FX_MQTT&&transport==COMM_TRANSPORT_MQTT)
            (void)a.on_mqtt_message(e.t_ms,e.topic,reinterpret_cast<const uint8_t *>(e.payload),std::strlen(e.payload),false);
        if(e.kind==FX_RTU&&transport==COMM_TRANSPORT_MODBUS_RTU){
            uint8_t request[64],reply[64];
            const size_t n=frame(e,m->rtu_slave_address,request);
            assert(a.on_rtu_frame(e.t_ms,request,n,reply,sizeof reply)>0);
        }
        if(e.kind!=FX_EXPECT)continue;
        // The real service timer, not a legacy LiveData read, drives expiry.
        a.tick(e.t_ms);
        energy_display_data_t d{};
        energy_gmr_read(r,e.t_ms,&d);
        assert(!d.simulated&&!d.consumers&&!d.history);
        const energy_display_reading_t readings[]={d.pv,d.grid,d.house};
        assert(gmr_explorer_refresh(&explorer,r,e.t_ms)==GMR_OK);
        assert(explorer.page.total_matches==3&&explorer.page.written==3);
        for(size_t k=0;k<3;k++){
            assert(readings[k].state==state(e.state[k]));
            if(e.state[k]==COMM_STATE_VALID)assert(readings[k].watts==e.value[k]);
            else assert(std::isnan(readings[k].watts));
            const auto &row=explorer.rows[k];
            assert(row.descriptor.handle==k+1&&row.sample.quality==quality(e.state[k]));
            assert(row.name_index==2*k+1&&row.value_index==2*k+2);
            if(e.state[k]==COMM_STATE_VALID)assert(row.sample.value.f64==e.value[k]);
        }
        if(e.state[1]==COMM_STATE_VALID){
            const auto dir=e.value[1]<0?ENERGY_DIR_EXPORT:e.value[1]>0?ENERGY_DIR_IMPORT:ENERGY_DIR_ZERO;
            assert(energy_grid_direction(d.grid)==dir);
        }else assert(energy_grid_direction(d.grid)==ENERGY_DIR_UNKNOWN);
    }
    assert(a.stop(60000));gmr_destroy(r);
}
// Exercise the non-legacy producer path with canonical Energy descriptors.
// The legacy fixture mapping has a different group so the adapter's
// legacy bridge cannot own or overwrite the three mapped power entities.
static const char *const power_names[]={
    "energy.pv_power","energy.grid_power","energy.house_power"};
static void register_power(gmr_t *r)
{
    for(unsigned i=0;i<3;i++){
        gmr_descriptor_t d{};
        d.handle=10+i;
        std::strcpy(d.name,power_names[i]);std::strcpy(d.group,"energy");
        std::strcpy(d.owner,"test");std::strcpy(d.unit,"W");
        d.type=GMR_F64;d.read_mask=GMR_LOCAL|GMR_TRANSPORT;
        d.write_mask=GMR_TRANSPORT;d.range_enabled=true;
        d.min=i==1?-1000000:0;d.max=1000000;
        d.modbus_mapped=true;d.modbus_address=400+2*i;d.modbus_words=2;
        d.wire_type=GMR_WIRE_S32;d.word_order=GMR_WORDS_HIGH_FIRST;
        gmr_handle_t h=0;assert(gmr_register(r,&d,&h)==GMR_OK&&h==10+i);
    }
}
static void heartbeat(CommunicationAdapter &a,const comm_mapping_t &m,comm_transport_t transport,
                      uint64_t t)
{
    if(transport==COMM_TRANSPORT_MQTT){
        const std::string value=std::to_string(t);
        assert(a.on_mqtt_message(t,m.mqtt_heartbeat_topic,(const uint8_t *)value.data(),value.size(),false));
    }else{
        FxEntry e{};e.fc=6;e.address=m.rtu_bank_base+1;e.reg_count=1;e.regs[0]=uint16_t(t);
        uint8_t req[64],reply[64];const size_t n=frame(e,m.rtu_slave_address,req);
        assert(a.on_rtu_frame(t,req,n,reply,sizeof reply)==8);
    }
}
static bool set_power(CommunicationAdapter &a,const comm_mapping_t &m,comm_transport_t transport,
                      uint64_t now,unsigned i,int32_t value,unsigned seq)
{
    if(transport==COMM_TRANSPORT_MQTT){
        const std::string topic=std::string("test/hmi/")+power_names[i]+"/set";
        const std::string prefix="v1;"+std::to_string(seq)+";";
        const std::string body=prefix+std::to_string(value);
        const bool ok=a.on_mqtt_message(now,topic.c_str(),(const uint8_t *)body.data(),body.size(),false);
        comm_mqtt_reply_t reply{};
        if(a.take_mqtt_reply(&reply)){
            assert(std::string(reply.topic)==std::string("test/hmi/")+power_names[i]+"/ack");
            if(ok)assert(std::string(reply.payload)==prefix+"ok");
            else assert(std::string(reply.payload).find(prefix+"err;")==0);
        }else assert(!ok);
        return ok;
    }
    FxEntry e{};e.fc=16;e.address=400+2*i;e.reg_count=2;
    const uint32_t bits=static_cast<uint32_t>(value);
    e.regs[0]=uint16_t(bits>>16);e.regs[1]=uint16_t(bits);
    uint8_t req[64],reply[64];const size_t n=frame(e,m.rtu_slave_address,req);
    const size_t len=a.on_rtu_frame(now,req,n,reply,sizeof reply);
    if(len==8){assert(reply[1]==16&&std::memcmp(req,reply,6)==0);return true;}
    assert(len==5&&reply[1]==(16|0x80));return false;
}
static void expect_power(gmr_t *r,gmr_explorer_t &explorer,uint64_t t,
                         gmr_quality_t q,const int32_t *values)
{
    energy_display_data_t d{};energy_gmr_read(r,t,&d);
    assert(!d.simulated&&!d.consumers&&!d.history);
    const energy_display_reading_t shown[]={d.pv,d.grid,d.house};
    assert(gmr_explorer_refresh(&explorer,r,t)==GMR_OK);
    assert(explorer.page.total_matches==3&&explorer.page.written==3);
    for(unsigned i=0;i<3;i++){
        const auto &row=explorer.rows[i];
        assert(row.descriptor.handle==10+i&&row.sample.quality==q);
        assert(!std::strcmp(row.descriptor.name,power_names[i]));
        assert(shown[i].state==(q==GMR_VALID?ENERGY_DISPLAY_VALID:
            q==GMR_STALE?ENERGY_DISPLAY_STALE:ENERGY_DISPLAY_MISSING));
        char text[64],expected[64];
        gmr_explorer_value(&row,text,sizeof text);
        if(q==GMR_VALID){
            assert(values&&shown[i].watts==values[i]&&row.sample.value.f64==values[i]);
            std::snprintf(expected,sizeof expected,"%d W",int(values[i]));
        }else{assert(std::isnan(shown[i].watts));std::strcpy(expected,"--");}
        assert(!std::strcmp(text,expected));
        energy_format_power(text,sizeof text,shown[i]);
        if(q==GMR_VALID)std::snprintf(expected,sizeof expected,"%.2f kW",values[i]/1000.0);
        else std::strcpy(expected,"-- kW");
        assert(!std::strcmp(text,expected));
    }
    const auto direction=q!=GMR_VALID?ENERGY_DIR_UNKNOWN:
        values[1]<0?ENERGY_DIR_EXPORT:values[1]>0?ENERGY_DIR_IMPORT:ENERGY_DIR_ZERO;
    assert(energy_grid_direction(d.grid)==direction);
}
static void mapped_slice(comm_transport_t transport,const comm_mapping_t *fixture)
{
    auto *r=gmr_create(32),*bench=gmr_create(32);assert(r&&bench&&r!=bench);
    comm_signal_def_t signals[COMM_MAX_SIGNALS]{};
    for(int i=0;i<fixture->signal_count;i++){signals[i]=fixture->signals[i];signals[i].group="legacy";}
    comm_mapping_t m=*fixture;m.signals=signals;
    assert(comm_gmr_register_mapping(r,&m,1)==GMR_OK);
    register_power(r);
    assert(energy_gmr_bench_register(bench)==GMR_OK);
    assert(energy_gmr_bench_register(r)==GMR_CONFLICT);
    CommunicationAdapter a;
    if(transport==COMM_TRANSPORT_MQTT)assert(a.set_named_mqtt_prefix("test/hmi")==COMM_OK);
    assert(a.start({transport,&m,1000,r},0)==COMM_OK);
    if(transport==COMM_TRANSPORT_MQTT)a.on_mqtt_connection(0,true);
    gmr_explorer_t explorer;gmr_explorer_init(&explorer);
    assert(gmr_explorer_query(&explorer,"energy.",true));
    unsigned seq=0;
    expect_power(r,explorer,1,GMR_MISSING,nullptr);
    assert(!set_power(a,m,transport,2,0,100,++seq));
    expect_power(r,explorer,2,GMR_MISSING,nullptr);
    heartbeat(a,m,transport,3);
    const int32_t scenarios[][3]={{100,200,300},{400,-200,200},{100,0,100}};
    uint64_t now=10;
    for(const auto &values:scenarios){
        for(unsigned i=0;i<3;i++)assert(set_power(a,m,transport,now,i,values[i],++seq));
        expect_power(r,explorer,now,GMR_VALID,values);
        // A rejected out-of-range sample must not replace the last good value.
        assert(!set_power(a,m,transport,now+1,0,-1,++seq));
        expect_power(r,explorer,now+1,GMR_VALID,values);
        // An independent simulator can publish, but cannot mutate live registry.
        energy_display_data_t d{};
        assert(energy_gmr_bench_case(bench,0,now,&d)==GMR_OK&&d.simulated);
        assert(energy_gmr_bench_case(r,0,now,&d)!=GMR_OK);
        expect_power(r,explorer,now+1,GMR_VALID,values);
        now+=10;
    }
    // The inactive input can never revive or modify the selected registry.
    if(transport==COMM_TRANSPORT_MQTT){
        FxEntry e{};e.fc=16;e.address=402;e.reg_count=2;e.regs[1]=500;
        uint8_t req[64],reply[64];const size_t n=frame(e,m.rtu_slave_address,req);
        assert(a.on_rtu_frame(40,req,n,reply,sizeof reply)==0);
    }else{
        const char *body="v1;999;500";
        assert(!a.on_mqtt_message(40,"test/hmi/energy.grid_power/set",
            (const uint8_t *)body,std::strlen(body),false));
    }
    expect_power(r,explorer,40,GMR_VALID,scenarios[2]);
    // Explicit MQTT disconnect versus RTU heartbeat expiry.
    if(transport==COMM_TRANSPORT_MQTT)a.on_mqtt_connection(50,false);
    else {a.tick(1003);expect_power(r,explorer,1003,GMR_VALID,scenarios[2]);a.tick(1004);}
    now=1010;expect_power(r,explorer,now,GMR_STALE,nullptr);
    assert(!set_power(a,m,transport,now,1,500,++seq));
    if(transport==COMM_TRANSPORT_MQTT)a.on_mqtt_connection(now+1,true);
    assert(!set_power(a,m,transport,now+2,1,500,++seq));
    heartbeat(a,m,transport,now+3);
    expect_power(r,explorer,now+3,GMR_STALE,nullptr);
    for(unsigned i=0;i<3;i++)assert(set_power(a,m,transport,now+4,i,scenarios[0][i],++seq));
    expect_power(r,explorer,now+4,GMR_VALID,scenarios[0]);
    assert(a.stop(now+5));expect_power(r,explorer,now+5,GMR_STALE,nullptr);
    gmr_destroy(bench);gmr_destroy(r);
}
int main()
{
    const auto *mapping=fx_mapping();
    for(int i=0;i<FX_FIXTURE_COUNT;i++){
        run(fx_fixtures[i],COMM_TRANSPORT_MODBUS_RTU,mapping);
        run(fx_fixtures[i],COMM_TRANSPORT_MQTT,mapping);
    }
    mapped_slice(COMM_TRANSPORT_MODBUS_RTU,mapping);
    mapped_slice(COMM_TRANSPORT_MQTT,mapping);
    // Production proposals are unassigned, so no silent transport startup.
    auto *r=gmr_create(32);assert(r);assert(comm_gmr_bootstrap_energy(r)==GMR_OK);
    CommunicationAdapter a;
    assert(a.start({COMM_TRANSPORT_MODBUS_RTU,comm_production_mapping(),10000,r},0)!=COMM_OK);
    assert(a.start({COMM_TRANSPORT_MQTT,comm_production_mapping(),10000,r},0)!=COMM_OK);
    energy_display_data_t d{};energy_gmr_read(r,0,&d);
    assert(d.pv.state==ENERGY_DISPLAY_MISSING&&d.grid.state==ENERGY_DISPLAY_MISSING);
    gmr_destroy(r);
    std::printf("vertical slice: %d legacy fixtures + mapped/named lifecycles x 2 transports -> Energy/Explorer\n",FX_FIXTURE_COUNT);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp);src=p/"vertical.cpp";src.write_text(source,encoding="utf-8")
            mapping=json.loads((FIXTURES/"test_mapping.json").read_text(encoding="utf-8"))
            generated=p/"fixture_data.cpp";generated.write_text(fixture_data(mapping,load_fixtures()),encoding="utf-8")
            inc=["-I",str(GMR/"include"),"-I",str(COMPONENT/"include"),"-I",str(COMPONENT/"src"),"-I",str(TESTS),
                 "-I",str(APP/"energy"),"-I",str(APP/"gui_framework")]
            cc=shlex.split(os.environ.get("CC","cc"))
            cxx=shlex.split(os.environ.get("CXX","c++"))
            objs=[]
            for f in [APP/"energy/energy_gmr.c",APP/"energy/energy_gmr_bench.c",
                      APP/"energy/energy_bench_scenarios.c",APP/"gui_framework/gmr_explorer_model.c"]:
                obj=p/(f.stem+".o");objs.append(str(obj))
                subprocess.run(cc+["-std=c99","-Wall","-Wextra","-Werror","-pedantic"]+inc+["-c",str(f),"-o",str(obj)],check=True)
            exe=p/("vertical.exe" if os.name=="nt" else "vertical")
            sources=[str(f) for f in sorted((COMPONENT/"src").glob("*.cpp"))]
            subprocess.run(cxx+["-std=c++17","-Wall","-Wextra","-Werror","-pedantic","-pthread","-fno-exceptions","-fno-rtti"]+inc+
                [str(src),str(generated),str(GMR/"src/gmr.cpp"),str(GMR/"src/gmr_cabinet.cpp")]+
                sources+objs+["-lm","-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)

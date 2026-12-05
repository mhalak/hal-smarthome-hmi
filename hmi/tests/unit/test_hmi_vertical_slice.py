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
#include "gmr_explorer_model.h"
#include <cassert>
#include <cstring>
#include <cstdio>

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
int main()
{
    const auto *mapping=fx_mapping();
    for(int i=0;i<FX_FIXTURE_COUNT;i++){
        run(fx_fixtures[i],COMM_TRANSPORT_MODBUS_RTU,mapping);
        run(fx_fixtures[i],COMM_TRANSPORT_MQTT,mapping);
    }
    // Production proposals are unassigned, so no silent transport startup.
    auto *r=gmr_create(32);assert(r);assert(comm_gmr_bootstrap_energy(r)==GMR_OK);
    CommunicationAdapter a;
    assert(a.start({COMM_TRANSPORT_MODBUS_RTU,comm_production_mapping(),10000,r},0)!=COMM_OK);
    assert(a.start({COMM_TRANSPORT_MQTT,comm_production_mapping(),10000,r},0)!=COMM_OK);
    energy_display_data_t d{};energy_gmr_read(r,0,&d);
    assert(d.pv.state==ENERGY_DISPLAY_MISSING&&d.grid.state==ENERGY_DISPLAY_MISSING);
    gmr_destroy(r);
    std::printf("vertical slice: %d fixtures x 2 transports -> real Energy/Explorer models\n",FX_FIXTURE_COUNT);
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
            for f in [APP/"energy/energy_gmr.c",APP/"gui_framework/gmr_explorer_model.c"]:
                obj=p/(f.stem+".o");objs.append(str(obj))
                subprocess.run(cc+["-std=c99","-Wall","-Wextra","-Werror","-pedantic"]+inc+["-c",str(f),"-o",str(obj)],check=True)
            exe=p/("vertical.exe" if os.name=="nt" else "vertical")
            sources=[str(f) for f in sorted((COMPONENT/"src").glob("*.cpp"))]
            subprocess.run(cxx+["-std=c++17","-Wall","-Wextra","-Werror","-pedantic","-pthread","-fno-exceptions","-fno-rtti"]+inc+
                [str(src),str(generated),str(GMR/"src/gmr.cpp")]+sources+objs+["-lm","-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)

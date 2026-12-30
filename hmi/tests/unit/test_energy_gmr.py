"""Energy uses a coherent GMR snapshot, including isolated bench writes."""
from pathlib import Path
import os, shlex, subprocess, tempfile, unittest
ROOT=Path(__file__).resolve().parents[2]/"firmware/components"
GMR=ROOT/"gmr"
ENERGY=ROOT/"application/energy"

class EnergyGmrTests(unittest.TestCase):
    def test_energy_registry(self):
        source=r"""
#include "energy_gmr.h"
#include "energy_gmr_bench.h"
#include "gmr_management.h"
#include "gmr_data.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void reg(gmr_t *r,const char *name,gmr_handle_t slot,const char *unit)
{
    gmr_descriptor_t d={0};d.handle=slot;d.type=GMR_F64;
    strcpy(d.name,name);strcpy(d.group,"energy");strcpy(d.owner,"test");strcpy(d.unit,unit);
    d.read_mask=GMR_LOCAL;d.write_mask=GMR_TRANSPORT;
    gmr_handle_t h=0;assert(gmr_register(r,&d,&h)==GMR_OK&&h==slot);
}
static void write(gmr_t *r,gmr_handle_t h,gmr_quality_t q,double v,uint64_t t)
{
    gmr_sample_t s={0};s.type=GMR_F64;s.quality=q;s.received_ms=t;s.value.f64=v;
    assert(gmr_write(r,GMR_TRANSPORT,h,&s)==GMR_OK);
}
static void reg_text(gmr_t *r,const char *name,gmr_handle_t slot)
{
    gmr_descriptor_t d={0};d.handle=slot;d.type=GMR_TEXT;
    strcpy(d.name,name);strcpy(d.group,"energy");strcpy(d.owner,"test");
    d.read_mask=GMR_LOCAL;d.write_mask=GMR_TRANSPORT;
    gmr_handle_t h=0;assert(gmr_register(r,&d,&h)==GMR_OK&&h==slot);
}
static void write_text(gmr_t *r,gmr_handle_t h,gmr_quality_t q,const char *text,uint64_t t)
{
    gmr_sample_t s={0};s.type=GMR_TEXT;s.quality=q;s.received_ms=t;
    if(q==GMR_VALID)snprintf(s.value.text,sizeof s.value.text,"%s",text);
    assert(gmr_write(r,GMR_TRANSPORT,h,&s)==GMR_OK);
}
/* Consumer slot k (1..8): name at handle 14+2k, power at 15+2k, as the transport registers them. */
static gmr_t *consumer_registry(const char *power_unit)
{
    gmr_t *r=gmr_create(32);assert(r);
    reg(r,"energy.house_power",3,"W");
    for(int k=1;k<=8;k++){
        char n[48];
        snprintf(n,sizeof n,"energy.consumer_%d_name",k);reg_text(r,n,(gmr_handle_t)(14+2*k));
        snprintf(n,sizeof n,"energy.consumer_%d_power",k);reg(r,n,(gmr_handle_t)(15+2*k),k==2?power_unit:"W");
    }
    return r;
}
/* Inject a producer commit at a deterministic point, after the registry
 * releases the reader's lock. Only energy_gmr.c calls this test wrapper. */
static bool publish_after_read,register_before_read;
static unsigned batches;
static void publish_pair(gmr_t *r,double watts,uint64_t t)
{
    gmr_update_t pair[2]={0};
    pair[0].handle=3;  /* House */
    pair[1].handle=17; /* Consumer 1 */
    for(size_t i=0;i<2;i++){
        pair[i].sample.quality=GMR_VALID;
        pair[i].sample.type=GMR_F64;
        pair[i].sample.received_ms=t;
        pair[i].sample.value.f64=watts;
    }
    assert(gmr_write_batch(r,GMR_TRANSPORT,pair,2)==GMR_OK);
}
gmr_result_t test_read_batch(gmr_t *r,gmr_actor_t actor,const gmr_handle_t *handles,size_t count,
                             uint64_t now,uint64_t revision,gmr_sample_t *out,gmr_versions_t *versions)
{
    if(register_before_read){
        register_before_read=false;
        reg(r,"energy.grid_power",2,"W");
    }
    batches++;
    const gmr_result_t result=gmr_read_batch_fenced(r,actor,handles,count,now,revision,out,versions);
    if(publish_after_read){
        publish_after_read=false;
        publish_pair(r,2000,now);
    }
    return result;
}
static void coherent_snapshot(void)
{
    gmr_t *r=consumer_registry("W");
    write_text(r,16,GMR_VALID,"Pump",1000);
    publish_pair(r,1000,1000);
    energy_display_data_t d;
    batches=0;
    publish_after_read=true;
    energy_gmr_read(r,1100,&d);
    assert(d.consumer_count==1&&d.house.watts==1000&&d.consumers[0].power.watts==1000);
    assert(!publish_after_read&&batches==1&&d.received_ms==1000);
    energy_gmr_read(r,1100,&d);
    assert(d.consumer_count==1&&d.house.watts==2000&&d.consumers[0].power.watts==2000);
    assert(d.received_ms==1100);
    /* A descriptor change before the copy must discard the entire view. */
    register_before_read=true;
    energy_gmr_read(r,1200,&d);
    assert(!register_before_read&&!d.has_sample&&d.house.state==ENERGY_DISPLAY_MISSING);
    assert(!d.consumers&&d.consumer_count==0&&d.consumers_state==ENERGY_DISPLAY_MISSING);
    write(r,2,GMR_VALID,-100,1200);
    energy_gmr_read(r,1200,&d);
    assert(d.grid.watts==-100&&d.house.watts==2000&&d.consumer_count==1);
    /* A shorter list must not expose consumers from the previous copy. */
    write_text(r,16,GMR_MISSING,NULL,1300);
    energy_gmr_read(r,1300,&d);
    assert(!d.consumers&&!d.consumer_count&&d.consumers_state==ENERGY_DISPLAY_MISSING);
    assert(d.house.watts==2000&&d.received_ms==1200);
    gmr_destroy(r);
}
static void consumers(void)
{
    const uint64_t t=1000;
    energy_display_data_t d;
    gmr_t *r=consumer_registry("W");
    energy_gmr_read(r,t,&d);
    assert(!d.consumers&&d.consumer_count==0&&d.consumers_state==ENERGY_DISPLAY_MISSING);
    /* The latest message listed three loads; the other slots are empty. */
    write_text(r,16,GMR_VALID,"Heat pump",t);write(r,17,GMR_VALID,1200,t);
    write_text(r,18,GMR_VALID,"EV charger",t);write(r,19,GMR_MISSING,0,t);
    write_text(r,20,GMR_VALID,"Other",t);write(r,21,GMR_INVALID,0,t);
    write(r,23,GMR_VALID,0,t);                     /* a power without a name is not a consumer */
    energy_gmr_read(r,t,&d);
    assert(d.consumers_state==ENERGY_DISPLAY_VALID&&d.consumer_count==3&&d.consumers);
    assert(!strcmp(d.consumers[0].name,"Heat pump")&&d.consumers[0].power.state==ENERGY_DISPLAY_VALID&&d.consumers[0].power.watts==1200);
    assert(!strcmp(d.consumers[1].name,"EV charger")&&d.consumers[1].power.state==ENERGY_DISPLAY_MISSING);
    assert(!strcmp(d.consumers[2].name,"Other")&&d.consumers[2].power.state==ENERGY_DISPLAY_INVALID);
    assert(!d.consumer_boundaries_verified);       /* producer's claim only: no shares of the house total */
    /* Zero is a reading. */
    write(r,17,GMR_VALID,0,t+1);
    energy_gmr_read(r,t+1,&d);
    assert(d.consumers[0].power.state==ENERGY_DISPLAY_VALID&&d.consumers[0].power.watts==0);
    /* Older than Energy's 30 s ceiling: the whole list is stale, names included. */
    energy_gmr_read(r,t+30001,&d);
    assert(d.consumer_count==0&&!d.consumers&&d.consumers_state==ENERGY_DISPLAY_STALE);
    /* A stale or invalid slot marks the list, never a partial one. */
    write_text(r,18,GMR_STALE,NULL,t+2);
    energy_gmr_read(r,t+2,&d);
    assert(d.consumer_count==0&&d.consumers_state==ENERGY_DISPLAY_STALE);
    write_text(r,18,GMR_INVALID,NULL,t+3);
    energy_gmr_read(r,t+3,&d);
    assert(d.consumer_count==0&&d.consumers_state==ENERGY_DISPLAY_INVALID);
    gmr_destroy(r);
    /* A slot with the wrong descriptor makes the list invalid. */
    r=consumer_registry("kW");
    write(r,3,GMR_VALID,1200,t);
    write_text(r,16,GMR_VALID,"Heat pump",t);write(r,17,GMR_VALID,1200,t);
    energy_gmr_read(r,t,&d);
    assert(d.house.watts==1200&&d.consumer_count==0&&d.consumers_state==ENERGY_DISPLAY_INVALID);
    gmr_destroy(r);
    /* An incomplete descriptor set must not hide valid scalar data. */
    r=gmr_create(16);assert(r);
    reg(r,"energy.house_power",3,"W");reg_text(r,"energy.consumer_1_name",16);
    write(r,3,GMR_VALID,0,t);
    energy_gmr_read(r,t,&d);
    assert(d.has_sample&&d.house.watts==0&&!d.consumers&&d.consumers_state==ENERGY_DISPLAY_INVALID);
    gmr_destroy(r);
}
int main(void)
{
    energy_display_data_t d;
    energy_gmr_read(NULL,0,&d);
    assert(d.pv.state==ENERGY_DISPLAY_MISSING&&!d.simulated);
    gmr_t *r=gmr_create(8);assert(r);
    reg(r,"energy.pv_power",1,"W");
    reg(r,"energy.grid_power",2,"W");
    reg(r,"energy.house_power",3,"W");
    energy_gmr_read(r,0,&d);
    assert(d.pv.state==ENERGY_DISPLAY_MISSING&&d.grid.state==ENERGY_DISPLAY_MISSING);
    const uint64_t t=UINT64_C(4294967296)+100;
    write(r,1,GMR_VALID,1800,t);write(r,2,GMR_VALID,-600,t);write(r,3,GMR_VALID,1200,t);
    energy_gmr_read(r,t,&d);
    assert(d.has_sample && d.received_ms==t);
    assert(d.pv.state==ENERGY_DISPLAY_VALID&&d.pv.watts==1800&&d.house.watts==1200);
    assert(energy_grid_direction(d.grid)==ENERGY_DIR_EXPORT&&!d.simulated&&!d.history&&!d.consumers);
    write(r,2,GMR_VALID,0,t+1);
    energy_gmr_read(r,t+1,&d);assert(energy_grid_direction(d.grid)==ENERGY_DIR_ZERO);
    energy_gmr_read(r,t+30001,&d);
    assert(d.pv.state==ENERGY_DISPLAY_STALE&&d.grid.state==ENERGY_DISPLAY_VALID);
    write(r,1,GMR_INVALID,0,t+30002);write(r,2,GMR_STALE,0,t+30002);
    write(r,3,GMR_VALID,-1,t+30002);
    energy_gmr_read(r,t+30002,&d);
    assert(d.pv.state==ENERGY_DISPLAY_INVALID&&d.grid.state==ENERGY_DISPLAY_STALE&&d.house.state==ENERGY_DISPLAY_INVALID);
    assert(isnan(d.pv.watts)&&isnan(d.grid.watts)&&isnan(d.house.watts));
    gmr_destroy(r);
    r=gmr_create(8);reg(r,"energy.pv_power",1,"kW");reg(r,"energy.grid_power",2,"W");
    write(r,2,GMR_VALID,10,1);
    energy_gmr_read(r,1,&d);
    assert(d.pv.state==ENERGY_DISPLAY_INVALID&&d.grid.watts==10&&d.house.state==ENERGY_DISPLAY_MISSING);
    gmr_destroy(r);
    // Per-phase readings: currents in A, powers in signed W; a wrong unit is invalid.
    energy_gmr_read(NULL,0,&d);
    assert(d.phase_current[0].state==ENERGY_DISPLAY_MISSING&&d.phase_power[2].state==ENERGY_DISPLAY_MISSING);
    r=gmr_create(16);assert(r);
    reg(r,"energy.l1_current",4,"A");reg(r,"energy.l2_current",5,"A");reg(r,"energy.l3_current",6,"W");
    reg(r,"energy.l1_power",7,"W");reg(r,"energy.l3_power",9,"W");
    write(r,4,GMR_VALID,12.4,t);write(r,5,GMR_VALID,0,t);write(r,6,GMR_VALID,3,t);
    write(r,7,GMR_VALID,-1500,t);write(r,9,GMR_VALID,2800,t);
    energy_gmr_read(r,t,&d);
    assert(d.phase_current[0].state==ENERGY_DISPLAY_VALID&&fabs(d.phase_current[0].watts-12.4)<1e-9);
    assert(d.phase_current[1].state==ENERGY_DISPLAY_VALID&&d.phase_current[1].watts==0);
    assert(d.phase_current[2].state==ENERGY_DISPLAY_INVALID);
    assert(d.phase_power[0].watts==-1500&&d.phase_power[1].state==ENERGY_DISPLAY_MISSING&&d.phase_power[2].watts==2800);
    assert(d.pv.state==ENERGY_DISPLAY_MISSING&&d.grid.state==ENERGY_DISPLAY_MISSING);
    write(r,4,GMR_VALID,-1,t+1);
    energy_gmr_read(r,t+1,&d);
    assert(d.phase_current[0].state==ENERGY_DISPLAY_INVALID&&d.phase_power[0].watts==-1500);
    gmr_destroy(r);
    // Day counters, tariff registers and the battery from the energy update message (#104).
    energy_gmr_read(NULL,0,&d);
    assert(d.pv_today.state==ENERGY_DISPLAY_MISSING&&d.tariff_low.state==ENERGY_DISPLAY_MISSING);
    assert(d.battery.state==ENERGY_DISPLAY_MISSING&&d.battery_soc.state==ENERGY_DISPLAY_MISSING&&!d.battery_installed);
    r=gmr_create(16);assert(r);
    energy_gmr_read(r,t,&d);
    assert(!d.battery_installed);                   /* no battery entity: nothing to show */
    reg(r,"energy.pv_today_energy",10,"kWh");reg(r,"energy.house_today_energy",11,"kWh");
    reg(r,"energy.tariff_high_energy",12,"kWh");reg(r,"energy.tariff_low_energy",13,"W");
    reg(r,"energy.battery_power",14,"W");reg(r,"energy.battery_soc",15,"%");
    energy_gmr_read(r,t,&d);
    assert(d.battery_installed&&d.battery.state==ENERGY_DISPLAY_MISSING&&d.battery_soc.state==ENERGY_DISPLAY_MISSING);
    write(r,10,GMR_VALID,12.345,t);write(r,11,GMR_VALID,0,t);write(r,12,GMR_VALID,1234.567,t);
    write(r,13,GMR_VALID,5,t);write(r,14,GMR_VALID,-1200,t);write(r,15,GMR_VALID,55.5,t);
    energy_gmr_read(r,t,&d);
    assert(d.pv_today.state==ENERGY_DISPLAY_VALID&&d.pv_today.value==12.345);
    assert(d.house_today.state==ENERGY_DISPLAY_VALID&&d.house_today.value==0);
    assert(d.tariff_high.state==ENERGY_DISPLAY_VALID&&d.tariff_high.value==1234.567);
    assert(d.tariff_low.state==ENERGY_DISPLAY_INVALID&&isnan(d.tariff_low.value));   /* wrong unit */
    assert(d.battery.state==ENERGY_DISPLAY_VALID&&d.battery.watts==-1200);
    assert(d.battery_soc.state==ENERGY_DISPLAY_VALID&&d.battery_soc.value==55.5);
    write(r,10,GMR_STALE,0,t+1);write(r,15,GMR_INVALID,0,t+1);
    energy_gmr_read(r,t+1,&d);
    assert(d.pv_today.state==ENERGY_DISPLAY_STALE&&d.battery_soc.state==ENERGY_DISPLAY_INVALID);
    energy_gmr_read(r,t+30001,&d);
    assert(d.tariff_high.state==ENERGY_DISPLAY_STALE&&d.battery.state==ENERGY_DISPLAY_STALE);
    gmr_destroy(r);
    // Bench registry is explicitly simulator-owned; no transport writer.
    r=gmr_create(8);assert(energy_gmr_bench_register(r)==GMR_OK);
    for(unsigned i=0;i<4;i++){
        assert(energy_gmr_bench_case(r,i,100+i,&d)==GMR_OK&&d.simulated&&d.history_count==24);
        if(i==0)assert(d.grid.watts==-1000&&d.house.watts==2500&&d.battery_installed&&d.battery.watts==-1500);
        if(i==1)assert(d.grid.watts==-2500&&!d.battery_installed);
        if(i==2)assert(energy_grid_direction(d.grid)==ENERGY_DIR_IMPORT&&d.battery.watts==1800);
        assert(i==3 ? d.pv_today.state!=ENERGY_DISPLAY_VALID : d.pv_today.value==18.6);
        if(i==3)assert(d.pv.state==ENERGY_DISPLAY_STALE&&d.grid.state==ENERGY_DISPLAY_INVALID&&d.house.state==ENERGY_DISPLAY_MISSING);
        energy_display_data_t direct;
        energy_gmr_read(r,100+i,&direct);
        assert(direct.pv.state==d.pv.state&&direct.grid.state==d.grid.state&&direct.house.state==d.house.state);
    }
    gmr_sample_t s={0};s.type=GMR_F64;s.quality=GMR_VALID;s.received_ms=200;
    assert(gmr_write(r,GMR_TRANSPORT,1,&s)==GMR_DENIED);
    gmr_destroy(r);
    consumers();
    coherent_snapshot();
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp);src=p/"test.c";src.write_text(source,encoding="utf-8")
            inc=["-I",str(GMR/"include"),"-I",str(ENERGY)]
            cc=shlex.split(os.environ.get("CC","cc"))
            cxx=shlex.split(os.environ.get("CXX","c++"))
            objs=[]
            for f in [src,ENERGY/"energy_gmr.c",ENERGY/"energy_gmr_bench.c",ENERGY/"energy_bench_scenarios.c"]:
                obj=p/(f.stem+".o");objs.append(str(obj))
                hook=["-Dgmr_read_batch_fenced=test_read_batch"] if f.name=="energy_gmr.c" else []
                subprocess.run(cc+["-std=c99","-Wall","-Wextra","-Werror","-pedantic"]+hook+inc+["-c",str(f),"-o",str(obj)],check=True)
            exe=p/("test.exe" if os.name=="nt" else "test")
            subprocess.run(cxx+["-std=c++17","-Wall","-Wextra","-Werror","-pedantic","-pthread","-fno-exceptions","-fno-rtti"]+inc+
                [str(GMR/"src/gmr.cpp")]+objs+["-lm","-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)

"""Configuration-owned wire manifest decode and durable application."""
from pathlib import Path
import json, os, shlex, subprocess, tempfile, unittest
ROOT=Path(__file__).resolve().parents[2]/"firmware/components"
GMR=ROOT/"gmr"
CFG=ROOT/"platform_services/configuration"
BSP=ROOT/"bsp/storage"
FIXTURE=ROOT.parents[2]/"shared/fixtures/communication/v1/manifest_delivery.json"

class ManifestWireTests(unittest.TestCase):
    def test_wire_apply_and_recovery(self):
        source=r"""
#include "hmi_climate_schema.h"
#include "hmi_manifest_wire.h"
#include "hmi_climate_bench.h"
#include "gmr.h"
#include <cassert>
#include <cstring>
#include <cstdio>
#include "manifest_body_cases.h"

struct Store { uint8_t bytes[4096]{};size_t n=0;unsigned writes=0;bool fail=false; };
static hmi_storage_result_t read(void *ctx,const char *,const char *,uint8_t *out,size_t cap,size_t *n)
{
    auto &s=*static_cast<Store *>(ctx);
    if(!s.n)return HMI_STORAGE_NOT_FOUND;
    *n=s.n;
    if(cap<s.n)return HMI_STORAGE_BUFFER_TOO_SMALL;
    std::memcpy(out,s.bytes,s.n);
    return HMI_STORAGE_OK;
}
static hmi_storage_result_t commit(void *ctx,const char *,const char *,const uint8_t *data,size_t n)
{
    auto &s=*static_cast<Store *>(ctx);
    if(s.fail)return HMI_STORAGE_UNAVAILABLE;
    assert(n<=sizeof s.bytes);std::memcpy(s.bytes,data,n);s.n=n;s.writes++;
    return HMI_STORAGE_OK;
}
static gmr_handle_t find(gmr_t *r,const char *name)
{
    gmr_handle_t h=0;assert(gmr_find(r,GMR_LOCAL,name,&h)==GMR_OK);return h;
}
static void shared_body_cases()
{
    // The shared fixtures specify syntax only. Use matching synthetic trusted
    // schemas with optional metadata; the real climate schema still requires
    // floor and is exercised independently below.
    const gmr_collection_meta_def_t floor[]={{"floor",GMR_TEXT,false}};
    const gmr_collection_meta_def_t meter_meta[]={
        {"phase",GMR_U32,false},{"site",GMR_TEXT,false}};
    const gmr_collection_field_t meter_field[]={
        {"power","W",GMR_F64,GMR_LOCAL|GMR_SIMULATOR,GMR_SIMULATOR,0,false,0,0}};
    gmr_collection_schema_t schemas[]={*hmi_climate_schema(true),
        {"energy.meters",2,meter_field,1,meter_meta,2}};
    schemas[0].metadata=floor;
    const gmr_ledger_config_t range={1,32,10000,GMR_LEDGER_TEXT_WORDS};
    for(const auto &test:body_cases){
        std::printf("manifest body: %s\n",test.name);
        std::fflush(stdout);
        Store storage;
        const hmi_storage_port_t port={&storage,read,commit};
        const hmi_record_store_t store={&port,"test","manifest",sizeof storage.bytes};
        auto *registry=gmr_create(64);assert(registry);
        auto *config=hmi_gmr_config_create(registry,schemas,test.schemas,&range,nullptr,0,&store);
        assert(config&&hmi_gmr_config_boot(config)==HMI_GMR_CONFIG_OK);
        auto status=hmi_manifest_wire_apply(config,schemas,test.schemas,1,test.bytes,test.size);
        if(test.valid){
            assert(status==HMI_GMR_CONFIG_OK&&storage.writes==1);
            assert(hmi_gmr_config_revision(config)==1);
            const auto *m=hmi_gmr_config_manifest(config);
            assert(m&&m->entry_count==test.schemas);
            if(test.schemas==2){
                const auto handle=find(registry,"energy.meters.main.power");
                assert(handle);
                const auto &meter=m->entries[1].instances[0];
                assert(meter.metadata_count==2);
                assert(meter.metadata[0].type==GMR_U32&&meter.metadata[0].value.u32==3);
                assert(meter.metadata[1].type==GMR_TEXT&&
                    !std::strcmp(meter.metadata[1].value.text,"north"));
            }
        }else{
            assert(status==HMI_GMR_CONFIG_REJECTED&&storage.writes==0);
            assert(hmi_gmr_config_revision(config)==0);
            gmr_versions_t versions{};
            assert(gmr_versions(registry,&versions)==GMR_OK&&versions.count==0);
        }
        hmi_gmr_config_destroy(config);gmr_destroy(registry);
    }
}

int main()
{
    shared_body_cases();
    const auto *production=hmi_climate_schema(false),*bench=hmi_climate_schema(true);
    assert(production&&bench&&!std::strcmp(production->id,"climate.zones"));
    assert(production->field_count==4&&bench->field_count==4);
    for(size_t i=0;i<4;i++){
        assert(production->fields[i].write_mask==GMR_TRANSPORT);
        assert(bench->fields[i].write_mask==GMR_SIMULATOR);
        assert(!(production->fields[i].read_mask&GMR_SIMULATOR));
        assert(!(bench->fields[i].read_mask&GMR_TRANSPORT));
    }
    Store s;
    const hmi_storage_port_t port={&s,read,commit};
    const hmi_record_store_t store={&port,"bench","climate",sizeof s.bytes};
    auto *r=gmr_create(64);assert(r);
    hmi_gmr_config_t *c=nullptr;
    assert(hmi_climate_bench_boot(r,&store,&c)==HMI_GMR_CONFIG_OK&&c&&s.writes==1);
    const auto *m=hmi_gmr_config_manifest(c);
    assert(m&&m->revision==1&&m->entries[0].instance_count==2);
    const auto a=find(r,"climate.zones.sample_a.temperature");
    gmr_sample_t sample{};
    assert(gmr_read(r,GMR_LOCAL,a,0,&sample)==GMR_OK&&sample.quality==GMR_MISSING);
    sample.type=GMR_F32;sample.quality=GMR_VALID;sample.value.f32=22;
    assert(gmr_write(r,GMR_TRANSPORT,a,&sample)==GMR_DENIED);
    assert(gmr_write(r,GMR_SIMULATOR,a,&sample)==GMR_OK);
    auto apply = [&](uint64_t rev,const char *wire) {
        return hmi_manifest_wire_apply(c,bench,1,rev,
            reinterpret_cast<const uint8_t *>(wire),std::strlen(wire));
    };
    const char *good="S;climate.zones;1\nI;new_zone;New zone;floor=Upper floor\n";
    const char *bad[]={
        "I;new_zone;New zone;floor=Upper floor\n",
        "S;climate.zones;2\n",
        "S;climate.zones;01\n",
        "S;climate.zones;1\nI;new_zone;New zone;floor=\n",
        "S;climate.zones;1\nI;new_zone;New zone\n",
        "S;climate.zones;1\nI;new_zone;New zone;floor=Upper;floor=Other\n",
        "S;climate.zones;1\nI;new_zone;New zone;floor=Upper;permission=9\n",
        "S;climate.zones;1\nI;new_zone;New zone;floor=Upper;\n",
        "S;climate.zones;1\nI;new_zone;New zone;floor=bad=x\n",
        "S;climate.zones;1\nI;new_zone;\xff;floor=Upper\n",
        "S;climate.zones;1\nI;new_zone;New zone;floor=Upper",
        "S;climate.zones;1\nS;climate.zones;1\n"
    };
    for (auto wire: bad) {
        assert(apply(2,wire)==HMI_GMR_CONFIG_REJECTED);
        assert(hmi_gmr_config_revision(c)==1&&s.writes==1);
        assert(find(r,"climate.zones.sample_a.temperature")==a);
    }
    assert(apply(0,good)==HMI_GMR_CONFIG_REJECTED);
    uint8_t big[HMI_MANIFEST_WIRE_MAX+1]{};
    assert(hmi_manifest_wire_apply(c,bench,1,2,big,sizeof big)==HMI_GMR_CONFIG_REJECTED);
    assert(hmi_manifest_wire_apply(c,bench,1,2,big,4)==HMI_GMR_CONFIG_REJECTED);
    s.fail=true;
    assert(apply(2,good)==HMI_GMR_CONFIG_STORAGE_OLD);
    assert(hmi_gmr_config_revision(c)==1&&s.writes==1);
    assert(find(r,"climate.zones.sample_a.temperature")==a);
    s.fail=false;
    assert(apply(2,good)==HMI_GMR_CONFIG_OK&&s.writes==2);
    assert(apply(2,good)==HMI_GMR_CONFIG_UNCHANGED&&s.writes==2);
    assert(apply(1,good)==HMI_GMR_CONFIG_REJECTED);
    const auto added=find(r,"climate.zones.new_zone.temperature");
    assert(added!=a);
    hmi_gmr_config_destroy(c);gmr_destroy(r);c=nullptr;
    r=gmr_create(64);assert(r);
    assert(hmi_climate_bench_boot(r,&store,&c)==HMI_GMR_CONFIG_OK&&s.writes==2);
    assert(hmi_gmr_config_revision(c)==2&&find(r,"climate.zones.new_zone.temperature")==added);
    assert(gmr_read(r,GMR_LOCAL,added,0,&sample)==GMR_OK&&sample.quality==GMR_MISSING);
    gmr_handle_t h=0;
    assert(gmr_find(r,GMR_LOCAL,"climate.zones.sample_a.temperature",&h)==GMR_NOT_FOUND);
    hmi_gmr_config_destroy(c);gmr_destroy(r);c=nullptr;
    s.bytes[0]^=1;r=gmr_create(64);assert(r);
    assert(hmi_climate_bench_boot(r,&store,&c)==HMI_GMR_CONFIG_RECOVERY_REQUIRED&&!c&&s.writes==2);
    gmr_destroy(r);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp);src=p/"test.cpp";exe=p/("test.exe" if os.name=="nt" else "test")
            src.write_text(source,encoding="utf-8")
            grammar=json.loads(FIXTURE.read_text(encoding="utf-8"))["body_grammar"]
            cases=[]
            header=["struct BodyCase { const char *name; bool valid; size_t schemas; const uint8_t *bytes; size_t size; };"]
            for valid in (True,False):
                for case in grammar["valid" if valid else "invalid"]:
                    data=case["text"].encode("utf-8")
                    name=f"body_{len(cases)}"
                    header.append(f"static const uint8_t {name}[]={{"+",".join(map(str,data or b"\0"))+"};")
                    schema_count=2 if valid and "\nS;energy.meters;" in case["text"] else 1
                    cases.append("{"+json.dumps(case["name"])+f",{str(valid).lower()},{schema_count},{name},{len(data)}"+"}")
            header.append("static const BodyCase body_cases[]={"+",\n".join(cases)+"};")
            (p/"manifest_body_cases.h").write_text("\n".join(header),encoding="utf-8")
            inc=["-I",str(GMR/"include"),"-I",str(CFG),"-I",str(BSP)]
            cc=shlex.split(os.environ.get("CC","cc"))
            cxx=shlex.split(os.environ.get("CXX","c++"))
            objs=[]
            for f in [BSP/"storage_port.c",CFG/"hmi_record_store.c",CFG/"hmi_climate_schema.c",CFG/"hmi_climate_bench.c"]:
                obj=p/(f.stem+".o");objs.append(str(obj))
                subprocess.run(cc+["-std=c99","-Wall","-Wextra","-Werror","-pedantic"]+inc+["-c",str(f),"-o",str(obj)],check=True)
            subprocess.run(cxx+["-std=c++17","-Wall","-Wextra","-Werror","-pedantic","-pthread","-fno-exceptions","-fno-rtti"]+inc+
                [str(src),str(CFG/"hmi_manifest_wire.cpp"),str(CFG/"hmi_gmr_config.cpp"),str(GMR/"src/gmr.cpp"),str(GMR/"src/gmr_ledger.cpp"),
                str(GMR/"collections/dynamic_collections.cpp"),str(GMR/"collections/gmr_record.cpp")]+objs+["-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)


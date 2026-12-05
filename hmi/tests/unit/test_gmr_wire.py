"""GMR wire-encoding metadata and physical lookup (#54 increment B, step 1)."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

COMP = Path(__file__).resolve().parents[2] / "firmware/components/gmr"

SOURCE = r"""
#include "gmr.h"
#include <cassert>
#include <cstring>
#include <cstdio>

#define CHECK(c) do { if(!(c)) { std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#c); return 1; } } while(0)

static gmr_descriptor_t d(const char *name, gmr_type_t type, uint16_t address=0, uint16_t words=0,
                          gmr_wire_t wire=GMR_WIRE_NATIVE, gmr_word_order_t order=GMR_WORDS_HIGH_FIRST,
                          uint8_t decimals=0)
{
    gmr_descriptor_t x{};
    std::strcpy(x.name,name); std::strcpy(x.group,"energy"); std::strcpy(x.owner,"energy");
    x.type=type; x.read_mask=GMR_LOCAL|GMR_TRANSPORT; x.write_mask=GMR_TRANSPORT;
    if(words){ x.modbus_mapped=true; x.modbus_address=address; x.modbus_words=words; }
    x.wire_type=wire; x.word_order=order; x.decimals=decimals;
    return x;
}
static gmr_result_t reg(gmr_t *r, const gmr_descriptor_t &x, gmr_handle_t *h=nullptr)
{
    gmr_handle_t tmp=0; return gmr_register(r, &x, h?h:&tmp);
}

int main()
{
    // Zero is the default: an existing descriptor keeps its meaning (native width, no scaling).
    {
        gmr_t *r=gmr_create(16);
        gmr_descriptor_t native=d("a.native",GMR_F64,100,4);
        CHECK(native.wire_type==GMR_WIRE_NATIVE && native.word_order==GMR_WORDS_HIGH_FIRST && native.decimals==0);
        gmr_handle_t h=0;
        CHECK(reg(r,native,&h)==GMR_OK);
        gmr_descriptor_t back{};
        CHECK(gmr_describe(r,GMR_LOCAL,h,&back)==GMR_OK && back.wire_type==GMR_WIRE_NATIVE && back.decimals==0);
        gmr_destroy(r);
    }
    // Wire type, word order and scaling are stored and returned; canonical type stays separate.
    {
        gmr_t *r=gmr_create(16);
        gmr_handle_t h=0;
        CHECK(reg(r,d("p.s32",GMR_F64,10,2,GMR_WIRE_S32,GMR_WORDS_LOW_FIRST,2),&h)==GMR_OK);
        gmr_descriptor_t back{};
        CHECK(gmr_describe(r,GMR_LOCAL,h,&back)==GMR_OK);
        CHECK(back.type==GMR_F64 && back.wire_type==GMR_WIRE_S32 && back.word_order==GMR_WORDS_LOW_FIRST && back.decimals==2);
        CHECK(reg(r,d("p.u16",GMR_F64,12,1,GMR_WIRE_U16,GMR_WORDS_HIGH_FIRST,1))==GMR_OK);
        CHECK(reg(r,d("p.s16",GMR_F32,13,1,GMR_WIRE_S16))==GMR_OK);
        CHECK(reg(r,d("p.u32",GMR_U32,14,2,GMR_WIRE_U32,GMR_WORDS_LOW_FIRST,0))==GMR_OK);
        CHECK(reg(r,d("p.i32",GMR_I32,16,2,GMR_WIRE_NATIVE,GMR_WORDS_LOW_FIRST))==GMR_OK);   // native 2 words may choose the order
        // Identical repeat is idempotent; any difference in the wire metadata is a conflict.
        CHECK(reg(r,d("p.s32",GMR_F64,10,2,GMR_WIRE_S32,GMR_WORDS_LOW_FIRST,2))==GMR_OK);
        CHECK(reg(r,d("p.s32",GMR_F64,10,2,GMR_WIRE_S32,GMR_WORDS_HIGH_FIRST,2))==GMR_CONFLICT);
        CHECK(reg(r,d("p.s32",GMR_F64,10,2,GMR_WIRE_S32,GMR_WORDS_LOW_FIRST,3))==GMR_CONFLICT);
        CHECK(reg(r,d("p.s32",GMR_F64,10,2,GMR_WIRE_U32,GMR_WORDS_LOW_FIRST,2))==GMR_CONFLICT);
        gmr_destroy(r);
    }
    // Malformed wire metadata is rejected centrally and nothing is registered.
    {
        gmr_t *r=gmr_create(16);
        CHECK(reg(r,d("b.width1",GMR_F64,10,1,GMR_WIRE_S32))==GMR_BAD_ARGUMENT);          // width must match the wire type
        CHECK(reg(r,d("b.width4",GMR_F64,10,4,GMR_WIRE_S32))==GMR_BAD_ARGUMENT);
        CHECK(reg(r,d("b.width2",GMR_F64,10,2,GMR_WIRE_U16))==GMR_BAD_ARGUMENT);
        CHECK(reg(r,d("b.dec",GMR_F64,10,2,GMR_WIRE_S32,GMR_WORDS_HIGH_FIRST,7))==GMR_BAD_ARGUMENT);   // at most 6 decimals
        CHECK(reg(r,d("b.nativedec",GMR_F64,10,4,GMR_WIRE_NATIVE,GMR_WORDS_HIGH_FIRST,1))==GMR_BAD_ARGUMENT);
        CHECK(reg(r,d("b.intdec",GMR_I32,10,2,GMR_WIRE_S32,GMR_WORDS_HIGH_FIRST,1))==GMR_BAD_ARGUMENT); // no lossy scaling of an integer
        CHECK(reg(r,d("b.bool",GMR_BOOL,10,1,GMR_WIRE_U16))==GMR_BAD_ARGUMENT);
        CHECK(reg(r,d("b.text",GMR_TEXT,10,1,GMR_WIRE_U16))==GMR_BAD_ARGUMENT);
        CHECK(reg(r,d("b.order1",GMR_F64,10,1,GMR_WIRE_S16,GMR_WORDS_LOW_FIRST))==GMR_BAD_ARGUMENT);   // one word has no order
        CHECK(reg(r,d("b.order4",GMR_F64,10,4,GMR_WIRE_NATIVE,GMR_WORDS_LOW_FIRST))==GMR_BAD_ARGUMENT);
        CHECK(reg(r,d("b.wire9",GMR_F64,10,2,static_cast<gmr_wire_t>(9)))==GMR_BAD_ARGUMENT);
        CHECK(reg(r,d("b.order5",GMR_F64,10,2,GMR_WIRE_S32,static_cast<gmr_word_order_t>(5)))==GMR_BAD_ARGUMENT);
        CHECK(reg(r,d("b.unmapped",GMR_F64,0,0,GMR_WIRE_S32))==GMR_BAD_ARGUMENT);                    // wire metadata needs a mapping
        CHECK(reg(r,d("b.unmappedorder",GMR_F64,0,0,GMR_WIRE_NATIVE,GMR_WORDS_LOW_FIRST))==GMR_BAD_ARGUMENT);
        CHECK(reg(r,d("b.unmappeddec",GMR_F64,0,0,GMR_WIRE_NATIVE,GMR_WORDS_HIGH_FIRST,2))==GMR_BAD_ARGUMENT);
        gmr_versions_t v{}; CHECK(gmr_versions(r,&v)==GMR_OK && v.count==0 && v.revision==0);
        gmr_destroy(r);
    }
    // Overlap uses the real word span of the wire type.
    {
        gmr_t *r=gmr_create(16);
        CHECK(reg(r,d("o.a",GMR_F64,100,2,GMR_WIRE_S32))==GMR_OK);
        CHECK(reg(r,d("o.b",GMR_F64,101,1,GMR_WIRE_U16))==GMR_CONFLICT);
        CHECK(reg(r,d("o.c",GMR_F64,99,2,GMR_WIRE_S32))==GMR_CONFLICT);
        CHECK(reg(r,d("o.d",GMR_F64,102,1,GMR_WIRE_U16))==GMR_OK);
        gmr_destroy(r);
    }
    // Physical lookup: full word span, operation specific access, revision.
    {
        gmr_t *r=gmr_create(16);
        gmr_handle_t s32=0,u16=0,ro=0,wo=0,top=0,unmapped=0;
        CHECK(reg(r,d("l.s32",GMR_F64,100,2,GMR_WIRE_S32),&s32)==GMR_OK);
        CHECK(reg(r,d("l.u16",GMR_F64,102,1,GMR_WIRE_U16),&u16)==GMR_OK);
        gmr_descriptor_t readonly=d("l.readonly",GMR_F64,200,2,GMR_WIRE_S32);
        readonly.read_mask=GMR_LOCAL|GMR_TRANSPORT; readonly.write_mask=GMR_SYSTEM;
        CHECK(reg(r,readonly,&ro)==GMR_OK);
        gmr_descriptor_t writeonly=d("l.writeonly",GMR_F64,300,2,GMR_WIRE_S32);
        writeonly.read_mask=GMR_SYSTEM; writeonly.write_mask=GMR_TRANSPORT;
        CHECK(reg(r,writeonly,&wo)==GMR_OK);
        CHECK(reg(r,d("l.top",GMR_F64,65535,1,GMR_WIRE_U16),&top)==GMR_OK);
        CHECK(reg(r,d("l.unmapped",GMR_F64),&unmapped)==GMR_OK);
        gmr_versions_t v{}; CHECK(gmr_versions(r,&v)==GMR_OK);

        gmr_handle_t h=0; uint16_t off=99; uint64_t rev=0;
        CHECK(gmr_find_by_modbus(r,GMR_TRANSPORT,GMR_ACCESS_READ,100,&h,&off,&rev,nullptr)==GMR_OK && h==s32 && off==0 && rev==v.revision);
        CHECK(gmr_find_by_modbus(r,GMR_TRANSPORT,GMR_ACCESS_READ,101,&h,&off,&rev,nullptr)==GMR_OK && h==s32 && off==1);   // inside a value: the caller decides
        CHECK(gmr_find_by_modbus(r,GMR_TRANSPORT,GMR_ACCESS_READ,102,&h,&off,&rev,nullptr)==GMR_OK && h==u16 && off==0);
        CHECK(gmr_find_by_modbus(r,GMR_TRANSPORT,GMR_ACCESS_WRITE,100,&h,&off,&rev,nullptr)==GMR_OK && h==s32);
        CHECK(gmr_find_by_modbus(r,GMR_TRANSPORT,GMR_ACCESS_READ,65535,&h,&off,&rev,nullptr)==GMR_OK && h==top && off==0);
        // Not mapped: nothing is guessed, and an unmapped entity is never found by address.
        h=77;
        CHECK(gmr_find_by_modbus(r,GMR_TRANSPORT,GMR_ACCESS_READ,99,&h,&off,&rev,nullptr)==GMR_NOT_FOUND && h==77);
        CHECK(gmr_find_by_modbus(r,GMR_TRANSPORT,GMR_ACCESS_READ,103,&h,&off,&rev,nullptr)==GMR_NOT_FOUND);
        CHECK(gmr_find_by_modbus(r,GMR_TRANSPORT,GMR_ACCESS_READ,0,&h,&off,&rev,nullptr)==GMR_NOT_FOUND);
        // Read and write are checked separately.
        CHECK(gmr_find_by_modbus(r,GMR_TRANSPORT,GMR_ACCESS_READ,200,&h,&off,&rev,nullptr)==GMR_OK && h==ro);
        CHECK(gmr_find_by_modbus(r,GMR_TRANSPORT,GMR_ACCESS_WRITE,200,&h,&off,&rev,nullptr)==GMR_DENIED);
        CHECK(gmr_find_by_modbus(r,GMR_TRANSPORT,GMR_ACCESS_READ,300,&h,&off,&rev,nullptr)==GMR_DENIED);
        CHECK(gmr_find_by_modbus(r,GMR_TRANSPORT,GMR_ACCESS_WRITE,300,&h,&off,&rev,nullptr)==GMR_OK && h==wo);
        CHECK(gmr_find_by_modbus(r,GMR_SIMULATOR,GMR_ACCESS_READ,100,&h,&off,&rev,nullptr)==GMR_DENIED);
        // Bad arguments.
        CHECK(gmr_find_by_modbus(nullptr,GMR_TRANSPORT,GMR_ACCESS_READ,100,&h,&off,&rev,nullptr)==GMR_BAD_ARGUMENT);
        CHECK(gmr_find_by_modbus(r,static_cast<gmr_actor_t>(3),GMR_ACCESS_READ,100,&h,&off,&rev,nullptr)==GMR_BAD_ARGUMENT);
        CHECK(gmr_find_by_modbus(r,GMR_TRANSPORT,static_cast<gmr_access_t>(0),100,&h,&off,&rev,nullptr)==GMR_BAD_ARGUMENT);
        CHECK(gmr_find_by_modbus(r,GMR_TRANSPORT,static_cast<gmr_access_t>(3),100,&h,&off,&rev,nullptr)==GMR_BAD_ARGUMENT);
        CHECK(gmr_find_by_modbus(r,GMR_TRANSPORT,GMR_ACCESS_READ,100,nullptr,&off,&rev,nullptr)==GMR_BAD_ARGUMENT);
        CHECK(gmr_find_by_modbus(r,GMR_TRANSPORT,GMR_ACCESS_READ,100,&h,nullptr,&rev,nullptr)==GMR_BAD_ARGUMENT);
        CHECK(gmr_find_by_modbus(r,GMR_TRANSPORT,GMR_ACCESS_READ,100,&h,&off,nullptr,nullptr)==GMR_OK);       // revision is optional
        // The revision moves with structure, so a caller can detect a directory change between steps.
        gmr_handle_t extra=0;
        CHECK(reg(r,d("l.extra",GMR_F64,400,2,GMR_WIRE_S32),&extra)==GMR_OK);
        uint64_t rev2=0;
        CHECK(gmr_find_by_modbus(r,GMR_TRANSPORT,GMR_ACCESS_READ,100,&h,&off,&rev2,nullptr)==GMR_OK && rev2==rev+1);
        gmr_destroy(r);
    }
    // Revision fencing: the operation itself checks the structural revision under the registry lock,
    // so there is no window between a lookup and the read or write that used it.
    {
        gmr_t *r=gmr_create(16);
        gmr_handle_t a=0,b=0;
        CHECK(reg(r,d("f.a",GMR_F64,100,2,GMR_WIRE_S32),&a)==GMR_OK && reg(r,d("f.b",GMR_F64,102,2,GMR_WIRE_S32),&b)==GMR_OK);
        gmr_handle_t h=0; uint16_t off=0; uint64_t rev=0;
        CHECK(gmr_find_by_modbus(r,GMR_TRANSPORT,GMR_ACCESS_WRITE,100,&h,&off,&rev,nullptr)==GMR_OK);
        gmr_sample_t s{}; s.type=GMR_F64; s.quality=GMR_VALID; s.value.f64=5.0; s.received_ms=10;
        gmr_update_t up[2]={{a,s},{b,s}};
        gmr_sample_t out[2]{}; gmr_versions_t v{};
        // Matching revision: executed. Value writes do not move the structural revision.
        CHECK(gmr_write_batch_fenced(r,GMR_TRANSPORT,up,2,rev)==GMR_OK);
        gmr_handle_t hs[2]={a,b};
        CHECK(gmr_read_batch_fenced(r,GMR_TRANSPORT,hs,2,11,rev,out,&v)==GMR_OK && out[0].value.f64==5.0 && out[1].value.f64==5.0 && v.revision==rev);
        // A structural change since the lookup: nothing is read or written.
        gmr_handle_t extra=0;
        CHECK(reg(r,d("f.extra",GMR_F64,200,2,GMR_WIRE_S32),&extra)==GMR_OK);
        up[0].sample.value.f64=9.0; up[1].sample.value.f64=9.0; up[0].sample.received_ms=up[1].sample.received_ms=20;
        CHECK(gmr_write_batch_fenced(r,GMR_TRANSPORT,up,2,rev)==GMR_CONFLICT);
        std::memset(out,0x5A,sizeof out);
        CHECK(gmr_read_batch_fenced(r,GMR_TRANSPORT,hs,2,21,rev,out,&v)==GMR_CONFLICT);
        CHECK(out[0].quality==static_cast<gmr_quality_t>(0x5A5A5A5A));                                   // untouched
        gmr_sample_t now{}; CHECK(gmr_read(r,GMR_TRANSPORT,a,21,&now)==GMR_OK && now.value.f64==5.0);  // the write did not happen
        // A new lookup gives the new revision, and then both work.
        uint64_t rev2=0;
        CHECK(gmr_find_by_modbus(r,GMR_TRANSPORT,GMR_ACCESS_WRITE,100,&h,&off,&rev2,nullptr)==GMR_OK && rev2==rev+1);
        CHECK(gmr_write_batch_fenced(r,GMR_TRANSPORT,up,2,rev2)==GMR_OK);
        CHECK(gmr_read_batch_fenced(r,GMR_TRANSPORT,hs,2,22,rev2,out,nullptr)==GMR_OK && out[0].value.f64==9.0);
        // The rest of the batch contract is unchanged: all or nothing, permissions, duplicates, bad arguments.
        gmr_sample_t later=s; later.received_ms=30;
        gmr_update_t dup[2]={{a,later},{a,later}};
        CHECK(gmr_write_batch_fenced(r,GMR_TRANSPORT,dup,2,rev2)==GMR_CONFLICT);
        CHECK(gmr_write_batch_fenced(r,GMR_LOCAL,up,2,rev2)==GMR_DENIED);
        CHECK(gmr_write_batch_fenced(nullptr,GMR_TRANSPORT,up,2,rev2)==GMR_BAD_ARGUMENT);
        CHECK(gmr_read_batch_fenced(r,GMR_TRANSPORT,nullptr,2,23,rev2,out,nullptr)==GMR_BAD_ARGUMENT);
        CHECK(gmr_read_batch_fenced(r,GMR_SIMULATOR,hs,2,23,rev2,out,nullptr)==GMR_DENIED);
        gmr_destroy(r);
    }
    // Operation-scoped descriptor: obtained under the lookup's lock, only after that operation's access check.
    {
        gmr_t *r=gmr_create(16);
        gmr_handle_t rw=0,wo=0,ro=0;
        gmr_descriptor_t dd=d("e.rw",GMR_F64,100,2,GMR_WIRE_S32,GMR_WORDS_LOW_FIRST,2);
        CHECK(reg(r,dd,&rw)==GMR_OK);
        dd=d("e.writeonly",GMR_F64,200,2,GMR_WIRE_S32); dd.read_mask=GMR_LOCAL; dd.write_mask=GMR_TRANSPORT;
        CHECK(reg(r,dd,&wo)==GMR_OK);
        dd=d("e.readonly",GMR_F64,300,1,GMR_WIRE_U16); dd.write_mask=GMR_SYSTEM;
        CHECK(reg(r,dd,&ro)==GMR_OK);
        gmr_handle_t h=0; uint16_t off=0; uint64_t rev=0; gmr_descriptor_t got{};
        CHECK(gmr_find_by_modbus(r,GMR_TRANSPORT,GMR_ACCESS_READ,101,&h,&off,&rev,&got)==GMR_OK && h==rw && off==1);
        CHECK(got.handle==rw && !std::strcmp(got.name,"e.rw") && got.wire_type==GMR_WIRE_S32 && got.word_order==GMR_WORDS_LOW_FIRST && got.decimals==2);
        // A write-only entity gives its descriptor to its writer, and the generic describe stays read-gated.
        gmr_descriptor_t wd{};
        CHECK(gmr_find_by_modbus(r,GMR_TRANSPORT,GMR_ACCESS_WRITE,200,&h,&off,&rev,&wd)==GMR_OK && h==wo && !std::strcmp(wd.name,"e.writeonly"));
        gmr_descriptor_t viaDescribe{};
        CHECK(gmr_describe(r,GMR_TRANSPORT,wo,&viaDescribe)==GMR_DENIED && viaDescribe.name[0]==0);
        // Denied, not found and bad arguments leave every output untouched.
        gmr_descriptor_t sentinel{}; std::strcpy(sentinel.name,"untouched");
        h=77; off=77; rev=77;
        gmr_descriptor_t out=sentinel;
        CHECK(gmr_find_by_modbus(r,GMR_TRANSPORT,GMR_ACCESS_READ,200,&h,&off,&rev,&out)==GMR_DENIED);               // write-only is not readable
        CHECK(h==77 && off==77 && rev==77 && !std::strcmp(out.name,"untouched"));
        CHECK(gmr_find_by_modbus(r,GMR_TRANSPORT,GMR_ACCESS_WRITE,300,&h,&off,&rev,&out)==GMR_DENIED);              // read-only is not writable
        CHECK(h==77 && !std::strcmp(out.name,"untouched"));
        CHECK(gmr_find_by_modbus(r,GMR_SIMULATOR,GMR_ACCESS_READ,100,&h,&off,&rev,&out)==GMR_DENIED && !std::strcmp(out.name,"untouched"));
        CHECK(gmr_find_by_modbus(r,GMR_TRANSPORT,GMR_ACCESS_READ,500,&h,&off,&rev,&out)==GMR_NOT_FOUND && !std::strcmp(out.name,"untouched"));
        CHECK(gmr_find_by_modbus(r,GMR_TRANSPORT,GMR_ACCESS_READ,100,nullptr,&off,&rev,&out)==GMR_BAD_ARGUMENT && !std::strcmp(out.name,"untouched"));
        CHECK(gmr_find_by_modbus(r,GMR_TRANSPORT,GMR_ACCESS_READ,100,&h,&off,&rev,nullptr)==GMR_OK);           // the descriptor is optional
        gmr_destroy(r);
    }
    // The #66 lifecycle hazard: a dynamic entity is removed and reactivated at the SAME handle between
    // the lookup and the operation. The old revision must be refused without any mutation; a new lookup
    // sees MISSING until a fresh valid sample arrives.
    {
        gmr_t *r=gmr_create(8);
        const gmr_dynamic_range_t range{4,4,100,33};
        gmr_descriptor_t item=d("dyn.a",GMR_F64,100,4); item.handle=4;
        uint64_t r1=0,r2=0,r3=0;
        CHECK(gmr_replace_dynamic(r,&range,0,&item,1,&r1)==GMR_OK);
        gmr_sample_t first{}; first.type=GMR_F64; first.quality=GMR_VALID; first.value.f64=21.0; first.received_ms=5;
        CHECK(gmr_write(r,GMR_TRANSPORT,4,&first)==GMR_OK);
        gmr_handle_t h=0; uint16_t off=0; uint64_t rev=0; gmr_descriptor_t got{};
        CHECK(gmr_find_by_modbus(r,GMR_TRANSPORT,GMR_ACCESS_WRITE,100,&h,&off,&rev,&got)==GMR_OK && h==4 && rev==r1);
        // removed, then reactivated at the same handle and address
        CHECK(gmr_replace_dynamic(r,&range,r1,nullptr,0,&r2)==GMR_OK && r2>r1);
        CHECK(gmr_replace_dynamic(r,&range,r2,&item,1,&r3)==GMR_OK && r3>r2);
        gmr_sample_t stale=first; stale.value.f64=99.0; stale.received_ms=50;
        gmr_update_t up={4,stale};
        CHECK(gmr_write_batch_fenced(r,GMR_TRANSPORT,&up,1,rev)==GMR_CONFLICT);
        gmr_handle_t hs[1]={4}; gmr_sample_t outs[1]; std::memset(outs,0x5A,sizeof outs);
        CHECK(gmr_read_batch_fenced(r,GMR_TRANSPORT,hs,1,51,rev,outs,nullptr)==GMR_CONFLICT);
        CHECK(outs[0].quality==static_cast<gmr_quality_t>(0x5A5A5A5A));
        gmr_sample_t now{};
        CHECK(gmr_read(r,GMR_TRANSPORT,4,51,&now)==GMR_OK && now.quality==GMR_MISSING && now.value.f64==0.0);      // the stale write never happened
        // A new lookup carries the new revision and sees a fresh entity.
        uint64_t rev2=0;
        CHECK(gmr_find_by_modbus(r,GMR_TRANSPORT,GMR_ACCESS_READ,100,&h,&off,&rev2,&got)==GMR_OK && h==4 && rev2==r3);
        CHECK(gmr_read_batch_fenced(r,GMR_TRANSPORT,hs,1,52,rev2,outs,nullptr)==GMR_OK && outs[0].quality==GMR_MISSING);
        stale.received_ms=60;
        up.sample=stale;
        CHECK(gmr_write_batch_fenced(r,GMR_TRANSPORT,&up,1,rev2)==GMR_OK);
        CHECK(gmr_read_batch_fenced(r,GMR_TRANSPORT,hs,1,61,rev2,outs,nullptr)==GMR_OK && outs[0].quality==GMR_VALID && outs[0].value.f64==99.0);
        gmr_destroy(r);
    }
    std::puts("gmr wire: ok");
    return 0;
}
"""

class GmrWireTests(unittest.TestCase):
    def test_wire_metadata_and_physical_lookup(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp)
            (p / "test.cpp").write_text(SOURCE, encoding="utf-8")
            cxx = shlex.split(os.environ.get("CXX", "c++"))
            exe = p / "test"
            subprocess.run(cxx + ["-std=c++17", "-Wall", "-Wextra", "-Werror", "-pedantic", "-pthread",
                                  "-fno-exceptions", "-fno-rtti", "-I", str(COMP / "include"),
                                  str(p / "test.cpp"), str(COMP / "src/gmr.cpp"), "-o", str(exe)], check=True)
            run = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stderr)

if __name__ == "__main__":
    unittest.main()

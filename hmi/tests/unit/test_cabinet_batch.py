"""Concurrent Cabinet snapshots, acknowledgements and disconnects on an isolated GMR."""
from pathlib import Path
import os
import shlex
import subprocess as sp
import tempfile
import unittest

GMR = Path(__file__).resolve().parents[2] / "firmware/components/gmr"


class CabinetBatch(unittest.TestCase):
    def test_concurrent_frames(self):
        source = r"""
#include "gmr.h"
#include "gmr_cabinet.h"
#include <atomic>
#include <cassert>
#include <cstring>
#include <thread>

constexpr unsigned slots=GMR_CABINET_SLOTS;
constexpr unsigned mask=(1u<<slots)-1;
constexpr uint64_t now=1000;
static gmr_t *r;
static std::atomic<bool> go{false};

static void publish(bool phase)
{
    gmr_cabinet_view_t v{};
    v.flags=GMR_CABINET_ACTIVE|GMR_CABINET_POPUP;
    v.map_id=17;
    for(unsigned i=0;i<slots;i++)v.ids[i]=(phase?401:301)+i;
    assert(gmr_cabinet_publish(&v,now));
}

static bool respond()
{
    uint16_t view[20],feedback[20]={};
    assert(gmr_cabinet_view(r,view));
    assert(view[0]==1 && view[1]==5 && view[7]==17);
    assert(view[10]==301 || view[10]==401);
    std::memcpy(feedback,view+2,16);
    feedback[9]=mask;
    feedback[8]=view[10]==401?mask:0;
    for(unsigned i=0;i<slots;i++){
        assert(view[10+i]==view[10]+i);
        feedback[10+i]=view[10]+i;
    }
    return gmr_cabinet_feedback(r,feedback,now);
}

static bool inspect()
{
    gmr_cabinet_output_t s{};
    assert(gmr_cabinet_sample(now,&s));
    assert(s.session && s.revision && s.flags==5 && s.map_id==17);
    assert(s.ids[0]==301 || s.ids[0]==401);
    assert(!s.valid || s.valid==mask);
    assert(s.on==(s.valid && s.ids[0]==401?mask:0));
    for(unsigned i=0;i<slots;i++){
        assert(s.ids[i]==s.ids[0]+i);
        assert(s.age_ms[i]==(s.valid?s.ids[i]:UINT16_MAX));
    }
    return s.valid==mask;
}

template<class F> void repeat(F fn)
{
    while(!go.load())std::this_thread::yield();
    for(unsigned i=0;i<2000;i++)fn(i);
}

int main()
{
    r=gmr_create(32);
    assert(r && gmr_cabinet_start(r,7,now));
    publish(false);
    assert(!inspect() && respond() && inspect() && !respond());
    publish(true);
    assert(!inspect() && respond() && inspect());
    std::thread ui([]{repeat([](unsigned i){publish(i%2!=0);});});
    std::thread link([]{repeat([](unsigned){respond();});});
    std::thread reset([]{repeat([](unsigned i){if(i%8==0)gmr_cabinet_disconnect(r,now);else inspect();});});
    go=true;
    repeat([](unsigned){inspect();});
    ui.join();link.join();reset.join();
    gmr_cabinet_disconnect(r,now);
    assert(!inspect() && respond() && inspect() && !respond());
    gmr_cabinet_display(false,now);
    assert(!gmr_cabinet_active());
    gmr_cabinet_display(true,now);
    publish(false);
    assert(!inspect() && respond() && inspect());
    gmr_versions_t v{};
    assert(gmr_versions(r,&v)==GMR_OK && v.count==32 && v.capacity==32);
}
"""
        with tempfile.TemporaryDirectory() as work:
            folder = Path(work)
            probe = folder / "frames.cpp"
            probe.write_text(source, encoding="utf-8")
            exe = folder / ("frames.exe" if os.name == "nt" else "frames")
            cxx = shlex.split(os.environ.get("CXX", "c++"))
            sp.run(cxx + ["-std=c++17", "-pthread", "-O2", "-UNDEBUG",
                          "-Wall", "-Wextra", "-Werror", "-pedantic", "-fno-exceptions", "-fno-rtti",
                          "-fsanitize=undefined", "-fno-sanitize-recover=undefined", "-I", str(GMR/"include"),
                          str(probe), str(GMR/"src/gmr.cpp"), str(GMR/"src/gmr_cabinet.cpp"),
                          "-o", str(exe)], check=True)
            result = sp.run([str(exe)], text=True, capture_output=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stderr)

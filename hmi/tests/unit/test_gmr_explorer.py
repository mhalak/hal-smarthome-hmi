"""Host coverage of the read-only GMR Explorer model."""
from pathlib import Path
import os, shlex, subprocess, tempfile, unittest
ROOT=Path(__file__).resolve().parents[2]/"firmware/components"
GMR=ROOT/"gmr"
GUI=ROOT/"application/gui_framework"

class ExplorerTests(unittest.TestCase):
    def test_search_pages_and_quality(self):
        source=r"""
#include "gmr_explorer_model.h"
#include "gmr_management.h"
#include "gmr_data.h"
#include <assert.h>
#include <string.h>

static void reg(gmr_t *r,unsigned h,const char *name,const char *display,bool readable)
{
    gmr_descriptor_t d={0};d.handle=h;d.type=GMR_F64;
    strcpy(d.name,name);strcpy(d.display_name,display);strcpy(d.group,"energy");strcpy(d.owner,"test");strcpy(d.unit,"W");
    d.read_mask=readable?GMR_LOCAL:GMR_SYSTEM;d.write_mask=GMR_SYSTEM;d.max_age_ms=100;
    gmr_handle_t out=0;assert(gmr_register(r,&d,&out)==GMR_OK&&out==h);
}
int main(void)
{
    gmr_t *r=gmr_create(16);assert(r);
    reg(r,1,"energy.grid","Grid",true);
    reg(r,2,"energy.grid_aux","Grid auxiliary",true);
    reg(r,3,"energy.secret","Secret",false);
    reg(r,4,"energy.pv","Solar",true);
    reg(r,7,"energy.house","House",true);
    reg(r,8,"energy.other","Other",true);
    gmr_explorer_t m;gmr_explorer_init(&m);
    assert(gmr_explorer_refresh(&m,r,10)==GMR_OK&&m.page.total_matches==5&&m.page.written==4&&m.page.has_more);
    assert(gmr_explorer_next(&m,r,10)==GMR_OK&&m.page.written==1&&m.rows[0].descriptor.handle==8);
    assert(gmr_explorer_previous(&m,r,10)==GMR_OK&&m.rows[0].descriptor.handle==1);
    assert(gmr_explorer_query(&m,"grid",false));
    assert(gmr_explorer_refresh(&m,r,10)==GMR_OK&&m.exact&&m.page.total_matches==1&&m.rows[0].descriptor.handle==1);
    assert(gmr_explorer_query(&m,"grid",true));
    assert(gmr_explorer_refresh(&m,r,10)==GMR_OK&&!m.exact&&m.page.total_matches==2);
    assert(gmr_explorer_query(&m,"#7",false));
    assert(gmr_explorer_refresh(&m,r,10)==GMR_OK&&m.page.total_matches==1&&m.rows[0].descriptor.handle==7);
    assert(gmr_explorer_query(&m,"#3",false));
    assert(gmr_explorer_refresh(&m,r,10)==GMR_OK&&m.page.written==0);
    assert(!gmr_explorer_query(&m,"#99999999999",false));
    assert(gmr_explorer_query(&m,"",false));
    assert(gmr_explorer_refresh(&m,r,10)==GMR_OK);
    gmr_sample_t s={0};s.type=GMR_F64;s.quality=GMR_VALID;s.received_ms=10;s.value.f64=0;
    assert(gmr_write(r,GMR_SYSTEM,1,&s)==GMR_OK);
    assert(gmr_explorer_refresh(&m,r,10)==GMR_OK);
    char value[128];gmr_explorer_value(&m.rows[0],value,sizeof value);
    assert(!strcmp(value,"0 W"));
    assert(gmr_explorer_refresh(&m,r,111)==GMR_OK);
    gmr_explorer_value(&m.rows[0],value,sizeof value);assert(!strcmp(value,"--"));
    assert(!strcmp(gmr_explorer_quality(m.rows[0].sample.quality),"STALE"));
    assert(gmr_explorer_next(&m,r,111)==GMR_OK);
    reg(r,10,"energy.new","New",true);
    assert(gmr_explorer_refresh(&m,r,111)==GMR_OK&&m.depth==0&&m.page.total_matches==6);
    assert(gmr_explorer_refresh(&m,NULL,0)!=GMR_OK&&m.page.written==0);
    gmr_destroy(r);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp);src=p/"test.c";src.write_text(source,encoding="utf-8")
            inc=["-I",str(GMR/"include"),"-I",str(GUI)]
            cc=shlex.split(os.environ.get("CC","cc"))
            cxx=shlex.split(os.environ.get("CXX","c++"))
            objs=[]
            for f in [src,GUI/"gmr_explorer_model.c"]:
                obj=p/(f.stem+".o");objs.append(str(obj))
                subprocess.run(cc+["-std=c99","-Wall","-Wextra","-Werror","-pedantic"]+inc+["-c",str(f),"-o",str(obj)],check=True)
            exe=p/("test.exe" if os.name=="nt" else "test")
            subprocess.run(cxx+["-std=c++17","-Wall","-Wextra","-Werror","-pedantic","-pthread","-fno-exceptions","-fno-rtti"]+inc+[str(GMR/"src/gmr.cpp")]+objs+["-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)

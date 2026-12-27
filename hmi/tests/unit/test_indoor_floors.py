"""Floor selection and temperature colors use the shared climate contract."""
import json
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[3]
SHARED=ROOT/"shared/design"
APP=ROOT/"hmi/firmware/components/application/climate_shared"


class IndoorFloors(unittest.TestCase):
    def test_selection_and_palette(self):
        src=r"""
#include <assert.h>
#include "indoor_floors.h"
int main(void){
    indoor_zone_t z[]={
        {"a","A","Lower",{HVAC_VALID,0}},
        {"b","B","Upper",{HVAC_STALE,21}},
        {"a","Duplicate","Upper",{HVAC_VALID,22}},
        {"c","C","Lower",{HVAC_VALID,20}},
        {"d","D","Lower",{HVAC_MISSING,0}},
        {"e","E",NULL,{HVAC_VALID,15}},
        {"f","F","",{HVAC_INVALID,0}},
        {"g","G","Upper",{HVAC_VALID,NAN}},
        {"","Unknown","Roof",{HVAC_VALID,28}}
    };
    const size_t n=sizeof z/sizeof z[0];
    indoor_floor_t f=indoor_floor_select(z,n,NULL,0);
    assert(f.count==3 && f.index==0 && !strcmp(f.name,"Lower"));
    assert(f.average.total==3 && f.average.valid==2 && f.average.celsius==10);
    f=indoor_floor_select(z,n,"Lower",1);
    assert(f.index==1 && !strcmp(f.name,"Upper"));
    assert(f.average.total==2 && !f.average.valid && isnan(f.average.celsius));
    f=indoor_floor_select(z,n,"Lower",-1);
    assert(f.index==2 && !*f.name && f.average.valid==1 && f.average.total==2);
    assert(indoor_floor_select(z,n,"",1).index==0);
    assert(indoor_floor_select(z,n,"Upper",0).index==1);
    assert(indoor_floor_select(z,n,"Removed",0).index==0);
    assert(!indoor_floor_select(NULL,0,"Upper",1).count);
    assert(indoor_floor_select(z,1,"Lower",1).count==1);
    indoor_zone_t reorder[]={z[1],z[0]};
    assert(indoor_floor_select(reorder,2,"Upper",0).index==0);
    assert(indoor_floor_select(reorder,2,"Lower",0).index==1);
"""
        colors=json.loads((SHARED/"colors.json").read_text(encoding="utf-8"))
        bands=json.loads((SHARED/"climate-bands.json").read_text(encoding="utf-8"))
        start="-100"
        for band in bands:
            def color(key):
                return (band[key] if key in band else colors[band[key+"Token"]])[1:]
            if "upperExclusive" in band:
                end=band["upperExclusive"]
                readings=[f"HVAC_VALID,{start}",f"HVAC_VALID,{end}-0.01" if end else "HVAC_VALID,100"]
                start=str(end)
            else:
                readings=["HVAC_STALE,25","HVAC_VALID,NAN","HVAC_VALID,101","HVAC_MISSING,0"]
            for reading in readings:
                src+="{indoor_color_t c=indoor_color((hvac_reading_t){"+reading+"});"
                src+=f"assert(c.fill==0x{color('fill')} && c.text==0x{color('text')});"+"}\n"
        src+="return 0;}\n"
        with tempfile.TemporaryDirectory() as td:
            main=Path(td)/"test.c"
            exe=Path(td)/"test.exe"
            main.write_text(src,encoding="utf-8")
            subprocess.run(shlex.split(os.environ.get("CC","cc"))+[
                "-std=c99","-Wall","-Wextra","-Werror","-pedantic","-I",str(APP),
                str(main),"-lm","-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)

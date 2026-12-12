"""Energy visibility checks."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

ENERGY = Path(__file__).resolve().parents[2] / "firmware/components/application/energy"

SOURCE = r"""
#include <assert.h>
#include "energy_visibility.h"
int main(void){
    unsigned samples=0,presents=0;
    for(int tick=0;tick<120;tick++){
        energy_update_t a=energy_update_plan(true,true,false);
        samples+=a.sample;
        presents+=a.present;
        assert(!energy_update_plan(false,false,true).present);
    }
    assert(samples==120 && presents==0);
    for(int i=0;i<8;i++){
        energy_update_t show=energy_update_plan(false,true,true);
        assert(!show.sample && show.present);
        assert(!energy_update_plan(false,true,false).present);
    }
    energy_update_t both=energy_update_plan(true,true,true);
    assert(both.sample && both.present);
    energy_update_t hidden=energy_update_plan(true,false,true);
    assert(hidden.sample && !hidden.present);
    return 0;
}
"""


class EnergyTests(unittest.TestCase):
    def test_visibility(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            test = path / "test.c"
            test.write_text(SOURCE)
            exe = path / ("test.exe" if os.name == "nt" else "test")
            cc = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run(cc + ["-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic", "-O1", "-UNDEBUG",
                "-I", str(ENERGY), str(test), "-lm", "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)

    def test_live_timer_across_dashboard_and_settings(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            (path / "sdkconfig.h").write_text("#define CONFIG_HMI_DEVELOPMENT_SIMULATOR 0\n")
            (path / "gmr_data.h").write_text("typedef int gmr_t; gmr_t *gmr_global(void);\n")
            (path / "esp_heap_caps.h").write_text("""
#include <stdlib.h>
#define heap_caps_calloc(n,s,caps) (no_memory ? NULL : calloc(n,s))
""")
            (path / "esp_log.h").write_text("""
#define ESP_LOGI(tag,fmt,arg) ((void)(arg))
#define ESP_LOGW(...) ((void)0)
""")
            (path / "lvgl.h").write_text("""
#pragma once
typedef int lv_obj_t;
typedef int lv_timer_t;
lv_timer_t *lv_timer_create(void (*cb)(lv_timer_t *),unsigned period,void *user);
""")
            test = path / "test.c"
            test.write_text(r"""
#include <assert.h>
#include <stdbool.h>
static bool no_memory,on_screen,animation;
#include "energy_live.c"
static unsigned reads,renders,timers;
static uint64_t now;
static void (*callback)(lv_timer_t *);
static energy_display_state_t last;
static bool clock_now(uint64_t *out){*out=now;return true;}
lv_timer_t *lv_timer_create(void (*cb)(lv_timer_t *),unsigned period,void *user){
    static lv_timer_t t;
    assert(!user && period==1000);
    timers++;callback=cb;return &t;
}
gmr_t *gmr_global(void){static gmr_t r;return &r;}
void energy_gmr_read(gmr_t *r,uint64_t ms,energy_display_data_t *out){
    assert(r==gmr_global() && ms==now);
    reads++;
    *out=(energy_display_data_t){0};
    out->grid=(energy_display_reading_t){ms>120000?ENERGY_DISPLAY_STALE:ENERGY_DISPLAY_VALID,10};
}
bool energy_overview_on_screen(void){return on_screen;}
void energy_overview_animate(bool enable){animation=enable;}
void energy_overview_render(const energy_display_data_t *d){
    assert(on_screen && selected);
    renders++;last=d->grid.state;
    assert(no_memory ? !d->history_count : d->history_count==ENERGY_CHART_POINTS);
}
int main(int argc,char **argv){
    (void)argv;no_memory=argc>1;
    energy_live_start(clock_now);
    energy_live_start(clock_now);
    assert(timers==1 && reads==1 && !renders);
    for(int i=0;i<120;i++){now+=1000;callback(timer);}
    assert(reads==121 && !renders);
    if(chart)assert(!chart->view_cache.valid && chart->samples.sum_grid.count==46);
    on_screen=true;
    energy_live_select(true);
    assert(animation && renders==1 && last==ENERGY_DISPLAY_VALID);
    for(unsigned i=0;i<5;i++){
        energy_live_select(false);
        assert(!animation);
        energy_live_refresh();
        energy_live_select(true);
        energy_live_next_span();
    }
    assert(renders==11 && timers==1);
    if(chart)assert(chart->samples.sum_grid.count==46);
    on_screen=false; /* overlay */
    now+=1000;callback(timer);energy_live_refresh();
    assert(renders==11);
    on_screen=true;
    energy_live_select(true);
    assert(renders==12 && last==ENERGY_DISPLAY_STALE);
    free(chart);
    return 0;
}
""")
            exe = path / ("test.exe" if os.name == "nt" else "test")
            cc = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Werror", "-UNDEBUG",
                "-I", str(path), "-I", str(ENERGY), "-I", str(ENERGY.parent / "gui_framework"),
                str(test), "-lm", "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)
            subprocess.run([str(exe), "oom"], check=True)

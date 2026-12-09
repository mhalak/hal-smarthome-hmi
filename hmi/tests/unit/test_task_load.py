"""CPU load, busiest task, lowest stack and update-rate arithmetic of the System Manager."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

PRIVATE = Path(__file__).resolve().parents[2] / "firmware/components/platform_services/system_manager/private"


class TaskLoadTests(unittest.TestCase):
    def test_load_stack_and_rate(self):
        source = r"""
#include "task_load.h"
#include <assert.h>
#include <string.h>

static void set(hmi_task_sample_t *t,const char *name,uint32_t runtime,uint32_t stack)
{
    memset(t,0,sizeof *t);
    strcpy(t->name,name);t->runtime=runtime;t->stack_free_bytes=stack;
}
int main(void)
{
    hmi_task_sample_t prev[4],cur[4];
    hmi_task_load_t out;
    set(&prev[0],"IDLE0",1000,300);set(&prev[1],"IDLE1",2000,310);
    set(&prev[2],"lvgl",500,900);set(&prev[3],"hmi_diag",10,250);
    set(&cur[0],"IDLE0",1700,300);set(&cur[1],"IDLE1",2900,310);
    set(&cur[2],"lvgl",600,412);set(&cur[3],"hmi_diag",30,250);
    /* 1000 us elapsed: core 0 idle 700 -> 30 % busy, core 1 idle 900 -> 10 % busy, lvgl 100 us -> 10 %. */
    hmi_task_load_compute(prev,4,cur,4,1000,&out);
    assert(out.cpu_known&&out.core_load_pct[0]==30&&out.core_load_pct[1]==10);
    assert(out.busiest_pct==10&&!strcmp(out.busiest,"lvgl"));
    assert(out.stack_known&&out.stack_min_free_bytes==250&&!strcmp(out.stack_min,"hmi_diag"));
    /* A fully idle system is a valid 0 %, with no busiest task. */
    set(&cur[0],"IDLE0",2000,300);set(&cur[1],"IDLE1",3000,310);
    set(&cur[2],"lvgl",500,412);set(&cur[3],"hmi_diag",10,250);
    hmi_task_load_compute(prev,4,cur,4,1000,&out);
    assert(out.cpu_known&&out.core_load_pct[0]==0&&out.core_load_pct[1]==0);
    assert(out.busiest_pct==0&&out.busiest[0]==0);
    /* A fully busy core is 100 %; an idle delta above the elapsed time is clamped, never negative. */
    set(&cur[0],"IDLE0",1000,300);set(&cur[1],"IDLE1",5000,310);
    hmi_task_load_compute(prev,4,cur,4,1000,&out);
    assert(out.core_load_pct[0]==100&&out.core_load_pct[1]==0);
    /* Counter wrap between two samples is harmless. */
    set(&prev[0],"IDLE0",0xFFFFFF00u,300);set(&cur[0],"IDLE0",0x000000FFu,300);
    set(&cur[1],"IDLE1",2500,310);
    hmi_task_load_compute(prev,4,cur,4,1000,&out);
    assert(out.cpu_known&&out.core_load_pct[0]==49);      /* idle delta 0x1FF = 511 of 1000 -> 51 % idle */
    /* No previous sample or no elapsed time: CPU unknown, stack still known. */
    hmi_task_load_compute(NULL,0,cur,4,1000,&out);
    assert(!out.cpu_known&&out.stack_known);
    hmi_task_load_compute(prev,4,cur,4,0,&out);
    assert(!out.cpu_known&&out.stack_known&&out.stack_min_free_bytes==250);
    /* A missing idle task makes CPU unknown instead of guessing. */
    hmi_task_load_compute(prev+2,2,cur,4,1000,&out);
    assert(!out.cpu_known);
    /* A task created since the previous sample is ignored for load but counts for stack. */
    set(&cur[3],"new_task",50,40);
    hmi_task_load_compute(prev,4,cur,4,1000,&out);
    assert(out.stack_min_free_bytes==40&&!strcmp(out.stack_min,"new_task"));
    /* Long names are truncated and terminated; empty input is safe. */
    memset(cur[3].name,'n',sizeof cur[3].name);
    hmi_task_load_compute(prev,4,cur,4,1000,&out);
    assert(strlen(out.stack_min)==HMI_TASK_NAME_CAP-1);
    hmi_task_load_compute(prev,4,cur,0,1000,&out);
    assert(!out.cpu_known&&!out.stack_known);
    hmi_task_load_compute(prev,4,cur,4,1000,NULL);
    /* Rates. */
    uint32_t rate=99;
    assert(hmi_rate_per_s_x10(10,30,10000,&rate)&&rate==20);        /* 20 events in 10 s = 2.0 /s */
    assert(hmi_rate_per_s_x10(5,5,1000,&rate)&&rate==0);            /* zero events is a valid 0.0 /s */
    assert(hmi_rate_per_s_x10(0,1,3000,&rate)&&rate==3);            /* 0.33 /s -> 0.3 */
    rate=99;
    assert(!hmi_rate_per_s_x10(10,30,0,&rate)&&rate==99);           /* no time elapsed */
    assert(!hmi_rate_per_s_x10(30,10,1000,&rate)&&rate==99);        /* counter reset */
    assert(!hmi_rate_per_s_x10(0,1,1000,NULL));
    assert(hmi_rate_per_s_x10(0,UINT32_MAX,1,&rate)&&rate==UINT32_MAX);   /* saturates */
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            test = path / "test.c"
            test.write_text(source)
            exe = path / ("test.exe" if os.name == "nt" else "test")
            cc = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run(cc + ["-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic",
                "-I", str(PRIVATE), str(test), str(PRIVATE / "task_load.c"), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)

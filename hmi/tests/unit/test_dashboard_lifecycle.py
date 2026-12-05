"""Portable dashboard lifecycle and overlay navigation contracts."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

GUI=Path(__file__).resolve().parents[2]/"firmware/components/application/gui_framework"

class DashboardLifecycleTests(unittest.TestCase):
    def test_lifecycle(self):
        source=r"""
#include "hmi_dashboard.h"
#include <assert.h>
#include <string.h>

typedef struct {
    char events[64];size_t n;
    bool create_ok;
    uint32_t last_update;
} fake_t;
static void event(fake_t *f,char c){assert(f->n+1<sizeof f->events);f->events[f->n++]=c;f->events[f->n]=0;}
static bool create(void *p){fake_t *f=p;event(f,'C');return f->create_ok;}
static void activate(void *p){event(p,'A');}
static void deactivate(void *p){event(p,'D');}
static void update(void *p,uint32_t now){fake_t *f=p;f->last_update=now;event(f,'U');}
static void dismiss(void *p){event(p,'X');}
static hmi_dashboard_t descriptor(const char *id,fake_t *ctx)
{
    hmi_dashboard_t d={id,ctx,create,activate,deactivate,update,dismiss};
    return d;
}
int main(void)
{
    hmi_dashboard_registry_t r;
    hmi_dashboard_init(&r);
    fake_t a={.create_ok=true},b={.create_ok=true};
    hmi_dashboard_t d=descriptor("energy",&a),e=descriptor("water",&b);
    assert(hmi_dashboard_active(&r)==HMI_DASHBOARD_NONE);
    assert(!hmi_dashboard_show(&r,0));
    assert(!hmi_dashboard_start(&r));
    assert(hmi_dashboard_register(&r,&d));
    assert(!hmi_dashboard_register(&r,&d));
    assert(hmi_dashboard_register(&r,&e));
    assert(hmi_dashboard_count(&r)==2);
    assert(!strcmp(hmi_dashboard_id(&r,0),"energy")&&!strcmp(hmi_dashboard_id(&r,1),"water"));
    assert(hmi_dashboard_id(&r,2)==NULL);
    assert(a.n==0&&b.n==0);
    assert(hmi_dashboard_start(&r)&&hmi_dashboard_start(&r));
    assert(!strcmp(a.events,"C")&&!strcmp(b.events,"C"));
    assert(!hmi_dashboard_register(&r,&d));
    assert(hmi_dashboard_show(&r,0)&&hmi_dashboard_active(&r)==0);
    assert(hmi_dashboard_show(&r,0));
    hmi_dashboard_update(&r,123);
    assert(!strcmp(a.events,"CAU")&&a.last_update==123&&!strcmp(b.events,"C"));
    assert(!hmi_dashboard_show(&r,2)&&hmi_dashboard_active(&r)==0);
    assert(hmi_dashboard_show(&r,1));
    assert(!strcmp(a.events,"CAUD")&&!strcmp(b.events,"CA"));
    hmi_dashboard_hide(&r);hmi_dashboard_hide(&r);hmi_dashboard_update(&r,999);
    assert(hmi_dashboard_active(&r)==HMI_DASHBOARD_NONE&&!strcmp(b.events,"CAD"));
    hmi_dashboard_dismiss_details(&r);
    assert(!strcmp(a.events,"CAUDX")&&!strcmp(b.events,"CADX"));
    assert(hmi_dashboard_show(&r,1));
    assert(!strcmp(b.events,"CADXA"));
    // Failure is latched; no activation, no partial-start retry.
    hmi_dashboard_init(&r);a=(fake_t){.create_ok=true};b=(fake_t){0};
    d=descriptor("a",&a);e=descriptor("b",&b);
    assert(hmi_dashboard_register(&r,&d)&&hmi_dashboard_register(&r,&e));
    assert(!hmi_dashboard_start(&r)&&!hmi_dashboard_start(&r));
    assert(hmi_dashboard_state(&r)==HMI_DASHBOARD_FAILED);
    assert(!hmi_dashboard_show(&r,0));
    hmi_dashboard_dismiss_details(&r);hmi_dashboard_update(&r,10);
    assert(!strcmp(a.events,"C")&&!strcmp(b.events,"C"));
    // Bounded registration, optional lifecycle callbacks.
    hmi_dashboard_init(&r);
    const char *ids[]={"a","b","c","d","e","f","g","h"};
    for(size_t i=0;i<HMI_DASHBOARD_MAX;i++){
        hmi_dashboard_t x={ids[i],&a,create,activate,NULL,NULL,NULL};
        assert(hmi_dashboard_register(&r,&x));
    }
    d=descriptor("overflow",&a);
    assert(!hmi_dashboard_register(&r,&d));
    assert(!hmi_dashboard_register(NULL,&d));
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp);src=p/"dashboard.c";exe=p/("dashboard.exe" if os.name=="nt" else "dashboard")
            src.write_text(source,encoding="utf-8")
            cc=shlex.split(os.environ.get("CC","cc"))
            subprocess.run(cc+["-std=c99","-Wall","-Wextra","-Werror","-pedantic",
                "-I",str(GUI),str(src),str(GUI/"hmi_dashboard.c"),"-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)

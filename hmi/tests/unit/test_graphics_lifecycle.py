"""Portable graphics startup ordering and failure handling."""
from pathlib import Path
import os, shlex, subprocess, tempfile, unittest
GRAPHICS=Path(__file__).resolve().parents[2]/"firmware/components/graphics"

class GraphicsLifecycleTests(unittest.TestCase):
    def test_startup(self):
        source=r"""
#include "graphics_lifecycle.h"
#include <assert.h>
#include <string.h>
typedef struct { char events[16]; size_t n; char fail; } fake_t;
static bool step(fake_t *f,char c) {
    f->events[f->n++]=c;f->events[f->n]=0;return f->fail!=c;
}
static bool init(void *p){return step(p,'I');}
static bool lock(void *p){return step(p,'L');}
static void unlock(void *p){(void)step(p,'U');}
static bool light(void *p){return step(p,'B');}
static bool ui(void *p){return step(p,'C');}
int main(void) {
    fake_t f={0};
    const graphics_backend_t backend={&f,init,lock,unlock,light};
    graphics_status_t status=GRAPHICS_NOT_STARTED;
    assert(graphics_lifecycle_start(&status,&backend,ui,&f)==GRAPHICS_READY);
    assert(!strcmp(f.events,"ILCUB"));
    assert(graphics_lifecycle_start(&status,&backend,ui,&f)==GRAPHICS_READY);
    assert(!strcmp(f.events,"ILCUB"));
    const char fails[]={'I','L','C','B'};
    const char *events[]={"I","IL","ILCU","ILCUB"};
    const graphics_status_t errors[]={GRAPHICS_INIT_FAILED,GRAPHICS_LOCK_FAILED,GRAPHICS_UI_FAILED,GRAPHICS_BACKLIGHT_FAILED};
    for(size_t i=0;i<sizeof fails;i++){
        f=(fake_t){.fail=fails[i]};status=GRAPHICS_NOT_STARTED;
        assert(graphics_lifecycle_start(&status,&backend,ui,&f)==errors[i]);
        assert(!strcmp(f.events,events[i]));
        assert(graphics_lifecycle_start(&status,&backend,ui,&f)==errors[i]);
        assert(!strcmp(f.events,events[i]));
    }
    f=(fake_t){0};status=GRAPHICS_NOT_STARTED;
    assert(graphics_lifecycle_start(&status,&backend,NULL,&f)==GRAPHICS_BAD_ARGUMENT);
    assert(status==GRAPHICS_NOT_STARTED&&f.n==0);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp);src=p/"test.c";exe=p/("test.exe" if os.name=="nt" else "test")
            src.write_text(source,encoding="utf-8")
            cc=shlex.split(os.environ.get("CC","cc"))
            subprocess.run(cc+["-std=c99","-Wall","-Wextra","-Werror","-pedantic",
                "-I",str(GRAPHICS/"include"),"-I",str(GRAPHICS/"private"),str(src),
                str(GRAPHICS/"graphics_lifecycle.c"),"-o",str(exe)],check=True)
            subprocess.run([str(exe)],check=True)

"""The static scan experiment must stay isolated from the product firmware."""
from pathlib import Path
import subprocess
import tempfile
import unittest

FW = Path(__file__).resolve().parents[2] / "firmware"


class StaticRGB(unittest.TestCase):
    def test_isolation(self):
        for suffix in ("", ".bench", ".live", ".hwtest"):
            cfg = (FW / f"sdkconfig{suffix}.defaults").read_text().splitlines()
            self.assertEqual("CONFIG_HMI_STATIC_RGB_PROBE=y" in cfg, suffix == ".bench")
        kconfig = (FW / "main/Kconfig.projbuild").read_text()
        self.assertIn("depends on HMI_DEVELOPMENT_SIMULATOR && !HMI_COMM_ENABLE", kconfig)
        root = (FW / "components/platform_services/system_manager/system_manager.c").read_text()
        start = root.split("void system_manager_start(void)", 1)[1]
        self.assertRegex(start, r"^\s*\{\s*#if CONFIG_HMI_STATIC_RGB_PROBE\s+"
                                r"waveshare_static_rgb_probe\(\);\s+return;\s+#endif")

    def test_pattern_and_bounds(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "probe"
            subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                            "-I", str(FW / "components/bsp/private"), "-x", "c",
                            "-", "-o", str(exe)], text=True, check=True, input=r"""
#include <assert.h>
#include "rgb_probe_pattern.h"
static uint16_t a[800*480+2],b[800*480];
int main(void){
    a[0]=0x1234; a[800*480+1]=0x5678;
    rgb_probe_fill(a+1,b);
    assert(a[0]==0x1234 && a[800*480+1]==0x5678);
    for(unsigned i=0;i<800*480;i++)assert(a[i+1]==b[i]);
    for(unsigned x=0;x<800;x++){
        assert(b[x]==0x07e0);
        assert(b[479*800+x]==0xf800);
    }
    for(unsigned y=8;y<472;y++){
        assert(b[800*y]==0x07ff && b[800*y+799]==0xffe0);
        unsigned row=0;
        for(unsigned bit=0;bit<9;bit++)
            if(b[800*y+16+bit*6]==0xffff)row|=1u<<bit;
        assert(row==y);
    }
    assert(b[240*800+400]==0xffff);
}
""")
            subprocess.run([exe], check=True)

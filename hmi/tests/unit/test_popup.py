"""Host checks for the common popup's row configuration and progress limits."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

GUI = Path(__file__).resolve().parents[2] / "firmware/components/application/gui_framework"


class PopupTests(unittest.TestCase):
    def test_row_kinds_missing_values_and_ranges(self):
        src = r"""
#include <assert.h>
#include "hmi_popup_model.h"
int main(void) {
    hmi_popup_config_t cfg = {.title="Overview", .rows={
        {.kind=HMI_POPUP_FIELD, .name="Model", .value="A"},
        {.kind=HMI_POPUP_RANGE, .name="Usage", .percent=105},
        {.kind=HMI_POPUP_SECONDARY, .name="Remaining", .value="0 days"},
        {.kind=HMI_POPUP_NOTE, .value="Read only."}
    }};
    assert(hmi_popup_row_count(&cfg)==4);
    assert(hmi_popup_bar_value(cfg.rows[1].percent)==100);
    assert(hmi_popup_bar_value(99.99)==99);
    assert(hmi_popup_bar_value(0)==0);
    assert(hmi_popup_bar_value(-1)==-1);
    assert(hmi_popup_bar_value(NAN)==-1);
    assert(hmi_popup_bar_value(INFINITY)==-1);
    assert(hmi_popup_bar_value(125.1)==100);
    cfg.rows[1].kind=HMI_POPUP_END;
    assert(hmi_popup_row_count(&cfg)==1);
    for(size_t i=0;i<HMI_POPUP_MAX_ROWS;i++)cfg.rows[i].kind=HMI_POPUP_FIELD;
    assert(hmi_popup_row_count(&cfg)==HMI_POPUP_MAX_ROWS);
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "popup.c"
            p.write_text(src, encoding="utf-8")
            exe = p.with_suffix(".exe" if os.name == "nt" else "")
            cmd = shlex.split(os.environ.get("CC", "cc")) + [
                "-std=c99", "-Wall", "-Wextra", "-Werror", "-pedantic",
                "-I", str(GUI), str(p), "-lm", "-o", str(exe)]
            subprocess.run(cmd, check=True)
            subprocess.run([str(exe)], check=True)

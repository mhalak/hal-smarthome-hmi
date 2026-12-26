"""Replay the Water popup's touch path through the request-only gateway, offline."""
import json
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest


HMI = Path(__file__).resolve().parents[2]
COMPONENTS = HMI / "firmware/components"


class WaterDisarm(unittest.TestCase):
    def test_popup_to_request_frames(self):
        view = (COMPONENTS / "application/water/water_overview.c").read_text(encoding="utf-8")
        # Compile the actual callbacks with a minimal event source and an in-memory sink.
        def section(start, end):
            first = view.index(start)
            return view[first:view.index(end, first)]

        callbacks = "\n".join([
            section("static bool control_available(void)", "static void relay_on(void)"),
            section("static uint32_t ring_level(void)", "static void draw_hold("),
            section("static void finish_hold(const char *reason)\n{", "static const char *gateway_status(void)"),
            section("static void hold_touch(lv_event_t *e)", "static void bind_hold(void)"),
        ])
        comm = COMPONENTS / "communication"
        test = Path(__file__).with_name("communication") / "water_touch.c"
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work) / "touch.exe"
            (Path(work) / "touch_callbacks.inc").write_text(callbacks, encoding="utf-8")
            subprocess.run(shlex.split(os.environ.get("CC", "cc")) + [
                "-std=c11", "-Wall", "-Wextra", "-Werror", "-UNDEBUG",
                "-I", work, "-I", str(COMPONENTS / "application/gui_framework"),
                "-I", str(COMPONENTS / "gmr/include"), "-I", str(comm / "include"),
                "-I", str(comm / "src"), str(test), str(comm / "src/gateway_relay.c"),
                "-o", str(exe)], check=True)
            frames = subprocess.check_output([exe], text=True).splitlines()
        fixture = json.loads((HMI.parent / "shared/fixtures/water-open-v1.json").read_text())
        self.assertEqual([json.loads(line) for line in frames], fixture["frames"])
        self.assertIn('hold_caption=label(hold_button,"DISARM",TEXT)', view)

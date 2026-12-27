"""Render HMI preview PNGs on a host with a C compiler and an LVGL checkout.

Usage: python hmi/preview/render.py --lvgl path/to/lvgl --out build/preview

Builds LVGL (the version locked in hmi/firmware/main/idf_component.yml) with
hmi/preview/lv_conf.h, links the real Energy Overview view and bench
scenarios, and writes one PNG per scenario. Visual aid only: it does not
replace a firmware build or a check on the panel.
"""
import argparse
import os
import shlex
import struct
import subprocess
import sys
import zlib
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HERE = ROOT / "hmi/preview"
APP = ROOT / "hmi/firmware/components/application"
W, H = 800, 480


def png(path, bgrx):
    rows = b"".join(b"\x00" + bytes(px for i in range(y * W * 4, (y + 1) * W * 4, 4)
                                     for px in (bgrx[i + 2], bgrx[i + 1], bgrx[i]))
                    for y in range(H))

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(
            ">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 0))
                     + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))


def check_settings(cc, includes, lvgl, out):
    """Reuse the preview's locked LVGL build for the live settings flow."""
    config = APP.parent / "platform_services/configuration"
    storage = APP.parent / "bsp/storage"
    settings = APP / "settings"
    test = ROOT / "hmi/tests/integration/settings"
    sources = [test / "settings_flow.c",
               settings / "settings_view.c", settings / "connection_view.c",
               APP / "gui_framework/hmi_split_keyboard.c",
               config / "hmi_live_editor.c", config / "hmi_live_import.c", config / "hmi_live_config.c",
               config / "hmi_record_store.c", storage / "storage_port.c"]
    exe = out / "settings_flow"
    subprocess.run(cc + ["-std=gnu11", "-Wall", "-Wextra", "-Werror", "-O1", "-I", str(test), *includes,
                         "-I", str(APP / "private"), "-I", str(settings), "-I", str(config),
                         "-I", str(storage), *map(str, sources), *lvgl, "-lm", "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--lvgl", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    out = args.out.resolve()
    objects = out / "obj"
    objects.mkdir(parents=True, exist_ok=True)
    cc = shlex.split(os.environ.get("CC", "cc"))
    includes = ["-I", str(HERE), "-I", str(args.lvgl.resolve()), "-DLV_CONF_INCLUDE_SIMPLE",
                "-I", str(APP / "energy"), "-I", str(APP / "gui_framework")]
    sources = sorted((args.lvgl / "src").rglob("*.c"))

    def compile_one(index_source):
        index, source = index_source
        target = objects / f"lv{index}.o"
        subprocess.run(cc + ["-O1", "-w", *includes, "-c", str(source), "-o", str(target)], check=True)
        return str(target)

    with ThreadPoolExecutor(os.cpu_count() or 2) as pool:
        lvgl = list(pool.map(compile_one, enumerate(sources)))
    check_settings(cc, includes, lvgl, out)
    cabinet = out / "cabinet_preview"
    cab = APP / "cabinet"
    gui = APP / "gui_framework"
    subprocess.run(cc + ["-std=gnu99", "-Wall", "-Wextra", "-Werror", "-O1", *includes,
                         "-I", str(cab), "-I", str(gui), "-I", str(APP.parent / "gmr/include"),
                         str(HERE / "cabinet_preview.c"),
                         str(cab / "cabinet_overview.c"), str(cab / "cabinet_details.c"),
                         str(cab / "cabinet_graph.c"), str(cab / "cabinet_relay.c"),
                         str(gui / "hmi_popup.c"),
                         str(gui / "hmi_split_keyboard.c"), str(gui / "hmi_view_header.c"),
                         *lvgl, "-lm", "-o", str(cabinet)], check=True)
    subprocess.run([str(cabinet), "test-relay", "expect=SIMULATION", str(out / "cabinet.bgrx"),
                    "tap=730,144", "tap=618,118", "expect=kettle", "tap=34,110",
                    "tap=145,410", "expect=1-8 / 13", "tap=145,267", "expect=1-5 / 13",
                    "query=Garage", "tap=322,213", "expect=?", "touch=210,111",
                    "expect=RCD  ?", "expect=Not documented", "close",
                    "touch=478,111", "expect=Relay  ?", "close",
                    "tap=727,80", "expect=0.0 W", "close",
                    "query=X150A", "tap=322,213",
                    str(out / "cabinet_kettle.bgrx"), "tap=395,116", "expect=Active power",
                    str(out / "cabinet_meter.bgrx"), "close", "tap=735,458",
                    "query=X150A", "tap=322,213", "tap=395,116", "expect=Stale", "close",
                    "tap=735,458", "expect=Inventory unavailable",
                    "tap=735,458", "expect=Relay  1/60", "expect=49-53 / 60",
                    "view=1,49,49,5", "view=0,0,0,0",
                    "hold=526,104", "view=5,49,49,5", "close", "view=1,49,49,5",
                    "tap=145,410", "view=3,49,49,8", "tap=145,267", "view=1,49,49,5",
                    str(out / "cabinet_relays.bgrx"), "drag=510,96,0,51",
                    "expect=49-53 / 60", "touch=418,157", "expect=Modbus output  S4/O1", "close",
                    "touch=230,108", "expect=60 outputs", "expect=1-5 / 60",
                    "drag=476,332,0,-49", "expect=2-6 / 60", "expect=Select a row",
                    "view=1,0,2,5",
                    "touch=330,214", "expect=Relay  1/60", "touch=420,157",
                    "expect=Modbus output  S1/O2", "close",
                    "query=R1", "expect=1-5 / 11", "touch=330,214", "expect=Relay  1/60",
                    "touch=136,105", "expect=60 outputs", "expect=1-5 / 60",
                    "touch=315,214", "touch=52,106", "expect=60 outputs",
                    "touch=99,264", "touch=97,264", "expect=Phase    L2",
                    "touch=346,171", "expect=60 outputs", "touch=324,215",
                    "hold=222,105", "expect=60 paths", "close",
                    "tap=735,458", "expect=BENCH v1"], check=True)
    for raw in out.glob("cabinet*.bgrx"):
        png(raw.with_suffix(".png"), raw.read_bytes())
        raw.unlink()
    indoor = out / "indoor_preview"
    raw = out / "indoor_floors.bgrx"
    subprocess.run(cc + ["-std=gnu99", "-Wall", "-Wextra", "-Werror", "-O1", *includes,
                         "-I", str(APP / "climate_shared"), "-I", str(APP.parent / "gmr/include"),
                         str(HERE / "indoor_preview.c"), str(APP / "climate_shared/indoor_zone_view.c"),
                         *lvgl, "-lm", "-o", str(indoor)], check=True)
    subprocess.run([str(indoor), str(raw)], check=True)
    png(raw.with_suffix(".png"), raw.read_bytes())
    raw.unlink()
    water = out / "water_preview"
    raw = out / "water_filter.bgrx"
    subprocess.run(cc + ["-std=gnu99", "-Wall", "-Wextra", "-Werror", "-O1", *includes,
                         "-I", str(APP / "water"), "-I", str(APP.parent / "gmr/include"),
                         str(HERE / "water_preview.c"), str(APP / "water/water_overview.c"),
                         str(APP / "gui_framework/hmi_popup.c"),
                         *lvgl, "-lm", "-o", str(water)], check=True)
    subprocess.run([str(water), str(raw)], check=True)
    png(raw.with_suffix(".png"), raw.read_bytes())
    raw.unlink()
    exe = out / "energy_preview"
    app = [HERE / "energy_preview.c", APP / "energy/energy_overview.c",
           APP / "energy/energy_bench_scenarios.c", APP / "gui_framework/hmi_view_header.c"]
    subprocess.run(cc + ["-std=gnu99", "-Wall", "-Wextra", "-Werror", "-O1", *includes,
                         *map(str, app), *lvgl, "-lm", "-o", str(exe)], check=True)
    subprocess.run([str(exe), str(out / "energy")], check=True)
    for raw in sorted(out.glob("energy_*.bgrx")):
        png(raw.with_suffix(".png"), raw.read_bytes())
        raw.unlink()
        print(raw.with_suffix(".png").relative_to(out.parent))
    return 0


if __name__ == "__main__":
    sys.exit(main())

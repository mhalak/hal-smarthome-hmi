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

"""Check ESP32-S3 link-time internal DRAM headroom for live and integration."""

import argparse
from pathlib import Path
import re


# The live build that restored Wi-Fi leaves 167,472 bytes in this region.
# Leave room for small firmware changes while catching the history regression
# that left 151,272 bytes. Runtime allocations can further reduce free heap.
MIN_INTERNAL_DRAM_BYTES = 160 * 1024


def check_internal_dram(linker_map: str) -> int:
    region = re.search(
        r"^dram0_0_seg[ \t]+(0x[0-9a-fA-F]+)[ \t]+(0x[0-9a-fA-F]+)",
        linker_map, re.MULTILINE,
    )
    heap_start = re.search(
        r"^[ \t]+(0x[0-9a-fA-F]+)[ \t]+_heap_start[ \t]+=",
        linker_map, re.MULTILINE,
    )
    if not region or not heap_start:
        raise ValueError("ESP32-S3 linker map must contain dram0_0_seg and _heap_start")

    origin, length = (int(value, 16) for value in region.groups())
    start = int(heap_start[1], 16)
    end = origin + length
    if not origin <= start <= end:
        raise ValueError("_heap_start is outside dram0_0_seg")

    available = end - start
    if available < MIN_INTERNAL_DRAM_BYTES:
        raise ValueError(
            f"Internal DRAM headroom is {available} bytes; "
            f"the firmware requires at least {MIN_INTERNAL_DRAM_BYTES} bytes at link time"
        )
    return available


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("linker_map", type=Path)
    args = parser.parse_args()
    try:
        available = check_internal_dram(args.linker_map.read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")
    print(f"Link-time internal DRAM headroom: {available} bytes (minimum {MIN_INTERNAL_DRAM_BYTES})")


if __name__ == "__main__":
    main()

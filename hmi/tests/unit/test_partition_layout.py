"""Flash layout: one 4 MiB factory app for every variant, NVS kept in place."""
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[3]
FW = ROOT / "hmi/firmware"
MIB = 1024 * 1024


def size(text):
    text = text.strip()
    if text.upper().endswith("M"):
        return int(text[:-1]) * MIB
    if text.upper().endswith("K"):
        return int(text[:-1]) * 1024
    return int(text, 0)


def table():
    rows = {}
    for line in (FW / "partitions.csv").read_text().splitlines():
        if line.strip() and not line.lstrip().startswith("#"):
            name, kind, subtype, offset, length = [c.strip() for c in line.split(",")[:5]]
            rows[name] = (kind, subtype, int(offset, 0), size(length))
    return rows


def config(variant):
    values = {}
    files = ["sdkconfig.defaults"] + ([] if variant == "production" else [f"sdkconfig.{variant}.defaults"])
    for name in files:
        for line in (FW / name).read_text().splitlines():
            if line.startswith("CONFIG_"):
                key, value = line.split("=", 1)
                values[key] = value
    return values


class PartitionLayoutTests(unittest.TestCase):
    def test_table_keeps_nvs_and_grows_the_app(self):
        rows = table()
        # Same as the ESP-IDF default single-app table: settings survive a reflash.
        self.assertEqual(rows["nvs"], ("data", "nvs", 0x9000, 0x6000))
        self.assertEqual(rows["phy_init"], ("data", "phy", 0xF000, 0x1000))
        kind, subtype, offset, length = rows["factory"]
        self.assertEqual((kind, subtype, offset), ("app", "factory", 0x10000))
        self.assertGreaterEqual(length, 4 * MIB)
        self.assertEqual(offset % 0x10000, 0)
        self.assertLessEqual(max(o + n for _, _, o, n in rows.values()), 8 * MIB)
        self.assertFalse([r for r in rows.values() if r[1].startswith("ota")])
        self.assertEqual(rows["comm_cfg"], ("data", "nvs", 0x410000, 0x6000))
        # Energy chart history: its own NVS partition after the existing ones, so
        # nothing already on the board moves and settings never share its wear.
        kind, subtype, offset, length = rows["history"]
        self.assertEqual((kind, subtype, offset), ("data", "nvs", 0x416000))
        self.assertGreaterEqual(length, 0x40000)
        self.assertEqual(length % 0x1000, 0)
        self.assertEqual(rows["cabinet"], ("data","0x40",0x460000,0x80000))
        spans = sorted((o, o + n) for _, _, o, n in rows.values())
        self.assertTrue(all(a[1] <= b[0] for a, b in zip(spans, spans[1:])))

    def test_every_variant_uses_the_table(self):
        for variant in ("production", "bench", "hwtest", "live", "integration"):
            with self.subTest(variant=variant):
                c = config(variant)
                self.assertEqual(c.get("CONFIG_PARTITION_TABLE_CUSTOM"), "y")
                self.assertEqual(c.get("CONFIG_PARTITION_TABLE_CUSTOM_FILENAME"), '"partitions.csv"')
                self.assertEqual(c.get("CONFIG_ESPTOOLPY_FLASHSIZE_8MB"), "y")
                self.assertNotIn("CONFIG_PARTITION_TABLE_SINGLE_APP_LARGE", c)


if __name__ == "__main__":
    unittest.main()

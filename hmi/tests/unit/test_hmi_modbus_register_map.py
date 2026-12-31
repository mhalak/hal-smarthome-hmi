"""Cross-check the planning ledger against the UI, telemetry contract and RTU limits."""
import json
import re
import unittest
from datetime import datetime
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
CONFIG = ROOT / "shared/config"
APP = ROOT / "hmi/firmware/components/application"
PLAN = json.loads((CONFIG / "hmi_modbus_register_map.v1.json").read_text(encoding="utf-8"))
BLOCKS = {b["id"]: b for b in PLAN["blocks"]}


class RegisterMap(unittest.TestCase):
    def test_panel_utc_wire_contract(self):
        fixture = ROOT / "shared/fixtures/communication/v1/panel_utc.json"
        sample = json.loads(fixture.read_text(encoding="utf-8"))
        dt = datetime.fromisoformat(sample["sample_utc"])
        seq = sample["sequence"]
        words = [1, seq, 1, *divmod(int(dt.timestamp()), 65536),
                 dt.microsecond // 1000, sample["age_ms"], seq]
        self.assertEqual(words, sample["words"])
        groups = {g["id"]: g for g in BLOCKS["hmi"]["groups"]}
        self.assertIn("panel_utc", groups)
        bank = groups["panel_utc"]
        self.assertEqual((bank["first"], bank["last"], bank["fc"]),
                         (sample["address"], sample["address"] + len(words) - 1, "FC16"))
        self.assertEqual([(f["name"], f["type"]) for f in bank["fields"]],
                         [("hmi.utc." + key, "u32" if key == "unix_s" else "u16")
                          for key in ("version", "sequence_begin", "trusted", "unix_s",
                                      "millis", "age_ms", "sequence_commit")])

    def test_dashboard_ownership(self):
        ui = (APP / "gui_framework/product_ui.c").read_text(encoding="utf-8")
        ids = set(re.findall(r'\[\w+_PAGE\]\s*=\s*\{\w+_PAGE,\s*"([a-z0-9_]+)"', ui))
        self.assertTrue(ids)
        self.assertEqual(ids | {"hmi"}, set(BLOCKS))
        self.assertEqual(len(BLOCKS), len(PLAN["blocks"]))
        self.assertEqual(PLAN["status"], "design_only")
        self.assertEqual(BLOCKS["hmi"]["first"], 0)
        self.assertEqual(BLOCKS["cabinet"]["first"], 2000)
        for block in BLOCKS.values():
            self.assertEqual(block["first"] % 1000, 0)
            self.assertEqual(block["last"], block["first"] + 999)
            self.assertTrue((ROOT / block["reference"]).is_file())

    def test_masked_snapshots(self):
        for owner in ("energy", "water", "heating", "vrf"):
            for group in BLOCKS[owner]["groups"]:
                fields = group["fields"]
                self.assertEqual(group["fc"], "FC16")
                self.assertTrue(fields[0]["name"].endswith(".sequence_begin"))
                self.assertTrue(fields[-1]["name"].endswith(".sequence_commit"))
                masks = [f for f in fields if f["name"].endswith(".validity_bitmask")]
                self.assertEqual(len(masks), 1)
                self.assertEqual(masks[0]["type"], "u16")
                bits = [f["validity_bit"] for f in fields if "validity_bit" in f]
                self.assertEqual(bits, list(range(len(fields) - (4 if owner == "energy" else 3))))
                self.assertLessEqual(len(bits), 16)

    def test_space_and_field_widths(self):
        spans = PLAN["blocks"] + PLAN["extensions"]
        next_word = 0
        names = set()
        for block in sorted(spans, key=lambda b: b["first"]):
            self.assertEqual(block["first"], next_word, block["id"])
            self.assertLessEqual(next_word, block["last"])
            next_word = block["last"] + 1
            prev = block["first"] - 1
            for group in block.get("groups", []):
                self.assertGreater(group["first"], prev)
                self.assertIn(group["fc"], ["FC03", "FC16"])
                addr = group["first"]
                for field in group["fields"]:
                    self.assertEqual(addr, field["address"])
                    self.assertNotIn(field["name"], names)
                    names.add(field["name"])
                    width = {"u16": 1, "s16": 1, "u32": 2, "s32": 2,
                             "bytes96": 48, "bytes64": 32, "bytes16": 8, "bytes14": 7,
                             "bytes10": 5}[field["type"]]
                    addr += width
                self.assertEqual(group["last"], addr - 1)
                self.assertLessEqual(addr - group["first"], 64)
                self.assertLessEqual(group["last"], block["last"])
                prev = group["last"]
        self.assertEqual(next_word, 65536)

    def test_water_wire_contract(self):
        banks = BLOCKS["water"]["groups"]
        self.assertEqual([(b["id"], b["first"], b["last"]) for b in banks],
                         [("summary", 3000, 3017), ("filters", 3100, 3126),
                          ("softener", 3200, 3216), ("details", 3300, 3357),
                          ("maintenance", 3400, 3444)])
        self.assertEqual([f["address"] for f in banks[4]["fields"][2:-1]], list(range(3402,3444,7)))

    def test_cabinet_wire_contract(self):
        view, feedback = BLOCKS["cabinet"]["groups"]
        for bank, start, fc in [(view, 2000, "FC03"), (feedback, 2020, "FC16")]:
            self.assertEqual((bank["first"], bank["last"], bank["fc"]), (start, start + 19, fc))
            self.assertEqual(len(bank["fields"]), 16)
        self.assertEqual(BLOCKS["cabinet"]["last"] - feedback["last"], 960)
        self.assertEqual([f["name"] for f in view["fields"][-10:]],
                         ["cabinet.view.selected"] + [f"cabinet.view.row_{i}" for i in range(1, 10)])
        self.assertEqual([f["name"] for f in feedback["fields"][-12:]],
                         ["cabinet.feedback.on_mask", "cabinet.feedback.valid_mask"] +
                         [f"cabinet.feedback.age_{i}_ms" for i in range(10)])

    def test_energy_keeps_original_relative_layout(self):
        original = json.loads((CONFIG / "communication_signal_mapping.v1.json").read_text(encoding="utf-8"))
        bank = BLOCKS["energy"]["groups"][0]
        self.assertEqual(bank["last"] - bank["first"], original["modbus_rtu"]["commit_offset"])
        fields = bank["fields"][3:-1]
        self.assertEqual(len(fields), len(original["signals"]))
        for f, signal in zip(fields, original["signals"]):
            self.assertEqual(f["address"] - bank["first"], signal["reg_offset"])
            self.assertEqual(f["name"], "energy." + signal["id"])
            self.assertEqual(signal["word_order"], PLAN["word_order"])
            for key in ("type", "decimals", "validity_bit"):
                self.assertEqual(f[key], signal[key])

    def test_infrastructure(self):
        request, response = BLOCKS["hmi"]["groups"][-2:]
        self.assertEqual(request["last"] - request["first"], 49)
        self.assertEqual(response["first"], request["last"] + 1)
        self.assertEqual(response["last"] - request["first"], 82)
        windows = {w["id"]: w for w in PLAN["extensions"]}
        for key, width in [("climate", 32 * 4 * 33), ("directory", 16 + 105 * 128)]:
            region = windows[key]
            self.assertEqual(region["last"] - region["first"] + 1, width)

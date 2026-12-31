"""Host tests for the CommunicationAdapter (#16).

The shared scenario fixtures in shared/fixtures/communication/v1 are executed through
BOTH transports of the C++ adapter and must give identical canonical LiveData. The
generated fixture_data.inc is the only bridge from JSON to C++; hand-written boundary
cases live in hmi/tests/unit/communication/cases.cpp.
"""
import json
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
FIXTURES = ROOT / "shared/fixtures/communication/v1"
COMPONENT = ROOT / "hmi/firmware/components/communication"
GMR = ROOT / "hmi/firmware/components/gmr"
TESTS = Path(__file__).resolve().parent / "communication"
PRODUCTION_MAPPING = ROOT / "shared/config/communication_signal_mapping.v1.json"

TYPES = {"s16": "COMM_SIGNAL_S16", "u16": "COMM_SIGNAL_U16", "s32": "COMM_SIGNAL_S32",
         "u32": "COMM_SIGNAL_U32", "bool": "COMM_SIGNAL_BOOL"}
ORDER = {"high_first": "COMM_WORD_HIGH_FIRST", "low_first": "COMM_WORD_LOW_FIRST"}
STATE = {"missing": "COMM_STATE_MISSING", "valid": "COMM_STATE_VALID",
         "stale": "COMM_STATE_STALE", "invalid": "COMM_STATE_INVALID"}
SOURCE = {"no_data": "COMM_SOURCE_NO_DATA", "alive": "COMM_SOURCE_ALIVE", "lost": "COMM_SOURCE_LOST"}


def cs(text):
    return json.dumps(text)


def num(value):
    return "NAN" if value is None else repr(float(value))


def mapping_source(mapping):
    rows = []
    for s in mapping["signals"]:
        rows.append("{%s,%s,%s,%d,%s,%s,%s,%d,%s,%d,%d}" % (
            cs(s["id"]), cs(s["group"]), TYPES[s["type"]], s["decimals"], num(s["min"]), num(s["max"]),
            cs(s["mqtt_topic"]), s["reg_offset"], ORDER[s["word_order"]], s["validity_bit"], s["max_age_ms"]))
    rtu = mapping["modbus_rtu"]
    return ("static const comm_signal_def_t fx_signals[] = {\n  %s\n};\n"
            "static const comm_mapping_t fx_map = {COMM_MAPPING_VERSION,%s,%s,%d,%d,%d,%d,fx_signals,nullptr};\n"
            "const comm_mapping_t *fx_mapping() { return &fx_map; }\n" % (
                ",\n  ".join(rows), cs(mapping["name"]), cs(mapping["mqtt"]["heartbeat_topic"]),
                rtu["bank_base"], rtu["slave_address"], rtu["commit_offset"], len(mapping["signals"])))


def entries_source(fixture, ids):
    out = []
    for e in fixture["timeline"]:
        t = e["t_ms"]
        for msg in e.get("mqtt", []):
            out.append("{FX_MQTT,%d,%s,%s,0,0,0,{0},COMM_SOURCE_NO_DATA,{},{}}" % (t, cs(msg["topic"]), cs(msg["payload"])))
        for w in e.get("rtu", []):
            regs = ",".join(str(r) for r in w["registers"])
            out.append("{FX_RTU,%d,nullptr,nullptr,%d,%d,%d,{%s},COMM_SOURCE_NO_DATA,{},{}}" % (
                t, w["fc"], w["address"], len(w["registers"]), regs))
        if "expect" in e:
            sig = e["expect"]["signals"]
            assert set(sig) == set(ids), "every check must name every signal: %s" % fixture["name"]
            states = ",".join(STATE[sig[i]["state"]] for i in ids)
            values = ",".join(num(sig[i]["value"]) for i in ids)
            out.append("{FX_EXPECT,%d,nullptr,nullptr,0,0,0,{0},%s,{%s},{%s}}" % (
                t, SOURCE[e["expect"]["source"]], states, values))
    return out


def energy_banks():
    # Feed the real adapter with the offline producer's words. Expected
    # engineering values come independently from the Energy contract fixtures.
    sys.path.insert(0,str(ROOT/"tools"))
    import energy_modbus
    import energy_update
    rows=[]
    for path in sorted((ROOT/"shared/fixtures/energy/update_v1").glob("*.json")):
        fx=json.loads(path.read_text(encoding="utf-8"))
        if fx["expect"]["message"]!="accepted" or fx["age_ms"]>fx["timeout_ms"]:
            continue
        payload=bytes.fromhex(fx["payload_hex"]) if "payload_hex" in fx else fx["payload"].encode()
        result=energy_modbus.encode(payload,sequence=len(rows)+1,heartbeat=len(rows),
                                    age_ms=fx["age_ms"],timeout_ms=fx["timeout_ms"])
        values=[fx["expect"]["fields"][key] for key in energy_update.FIELDS]
        expected=[num(v.get("value")) for v in values]
        words=",".join(map(str,result["words"]))
        extended=energy_modbus.encode(payload,sequence=len(rows)+1,heartbeat=len(rows),
                                      age_ms=fx["age_ms"],timeout_ms=fx["timeout_ms"],version=2)
        rows.append("{{%s},{%s},{%s},%d,{%s}}" % (
            words, ",".join(expected), ",".join(map(str,extended["words"])),
            len(payload), ",".join(map(str,payload))))
    return "const FxEnergyBank fx_energy[] = {"+",\n".join(rows)+"};\nconst int FX_ENERGY_COUNT = %d;\n"%len(rows)


def fixture_data(mapping, fixtures):
    utc = json.loads((FIXTURES / "panel_utc.json").read_text(encoding="utf-8"))
    ids = [s["id"] for s in mapping["signals"]]
    parts = ['#include <cstdio>\n#include <cstring>\n#include "fixture_types.h"\n', mapping_source(mapping),energy_banks(),
             production_check_source(json.loads(PRODUCTION_MAPPING.read_text(encoding="utf-8")))]
    parts.append("const uint16_t fx_utc[8] = {%s};\n" % ",".join(map(str, utc["words"])))
    names = []
    for i, f in enumerate(fixtures):
        parts.append("static const FxEntry fx_entries_%d[] = {\n  %s\n};\n" % (i, ",\n  ".join(entries_source(f, ids))))
        names.append("{%s,%d,%d,fx_entries_%d}" % (cs(f["name"]), f["config"]["heartbeat_timeout_ms"],
                                                  sum(1 for _ in entries_source(f, ids)), i))
    parts.append("const FxFixture fx_fixtures[] = {%s};\nconst int FX_FIXTURE_COUNT = %d;\n" % (",".join(names), len(names)))
    return "\n".join(parts)


def production_check_source(data):
    lines = ["int fx_check_production(const comm_mapping_t *m) {", "  int bad = 0;",
             "#define EXPECT(c) do { if (!(c)) { std::fprintf(stderr, \"production mapping differs: %s\\n\", #c); bad++; } } while (0)",
             "  EXPECT(m->version == %d);" % data["version"],
             "  EXPECT(std::strcmp(m->name, %s) == 0);" % cs(data["name"]),
             "  EXPECT(m->mqtt_heartbeat_topic == nullptr && m->mqtt_energy_topic == nullptr && m->rtu_bank_base < 0 && m->rtu_slave_address == 0);",
             "  EXPECT(m->rtu_commit_offset == %d && m->signal_count == %d);" % (data["modbus_rtu"]["commit_offset"], len(data["signals"]))]
    for i, s in enumerate(data["signals"]):
        lines.append("  { const comm_signal_def_t &d = m->signals[%d];" % i)
        lines.append("    EXPECT(std::strcmp(d.id, %s) == 0 && std::strcmp(d.group, %s) == 0);" % (cs(s["id"]), cs(s["group"])))
        lines.append("    EXPECT(d.type == %s && d.decimals == %d && d.min == %s && d.max == %s);" % (
            TYPES[s["type"]], s["decimals"], num(s["min"]), num(s["max"])))
        lines.append("    EXPECT(d.mqtt_topic == nullptr && d.reg_offset == %d && d.word_order == %s);" % (s["reg_offset"], ORDER[s["word_order"]]))
        lines.append("    EXPECT(d.validity_bit == %d && d.max_age_ms == %d); }" % (s["validity_bit"], s["max_age_ms"]))
    lines += ["  return bad;", "}"]
    return "\n".join(lines) + "\n"


def load_fixtures():
    """Scenario fixtures (with a timeline); other fixtures in the folder have their own loaders."""
    out = [json.loads(p.read_text(encoding="utf-8")) for p in sorted(FIXTURES.glob("*.json"))
           if p.name != "test_mapping.json"]
    return [f for f in out if "timeline" in f]


PARITY = FIXTURES / "registry_ops_parity.json"
MANIFEST = FIXTURES / "manifest_delivery.json"
GTYPE = {"f64": "GMR_F64", "f32": "GMR_F32", "i32": "GMR_I32", "u32": "GMR_U32", "bool": "GMR_BOOL"}
GWIRE = {"native": "GMR_WIRE_NATIVE", "s16": "GMR_WIRE_S16", "u16": "GMR_WIRE_U16", "s32": "GMR_WIRE_S32", "u32": "GMR_WIRE_U32"}
GORDER = {"high_first": "GMR_WORDS_HIGH_FIRST", "low_first": "GMR_WORDS_LOW_FIRST"}
PXRESULT = {"ok": "PX_OK", "range": "PX_RANGE", "unavailable": "PX_UNAVAILABLE", "denied": "PX_DENIED", "unknown": "PX_UNKNOWN"}


def blit(text):
    """A C string literal of the UTF-8 bytes of text (octal escapes: safe for NUL and non-ASCII), and its byte length."""
    raw = text.encode("utf-8")
    out = []
    for b in raw:
        c = chr(b)
        out.append(c if 0x20 <= b < 0x7f and c not in '"\\?' else "\\%03o" % b)
    return '"%s"' % "".join(out), len(raw)


def manifest_source(data):
    """The staged-manifest delivery fixture as C++ data, run by manifest_wire_cases.cpp."""
    sessions, steps = [], []
    for i, s in enumerate(data["sessions"]):
        lit, n = blit(s["body"])
        sessions.append("{%s,%d,%s,%d}" % (cs(s["name"]), s["revision_floor"], lit, n))
        for st in s["steps"]:
            if "owner" in st:
                steps.append("{%d,1,\"\",\"\",%d,%s}" % (i, st["owner"], blit(st["reply"])[0]))
            else:
                steps.append("{%d,0,%s,%s,0,%s}" % (i, blit(st["topic"])[0], blit(st["payload"])[0], blit(st["reply"])[0]))
    frames = ["{%s,%s,%s,%s}" % (blit(f["topic"])[0], blit(f["payload"])[0], blit(f["reply"])[0], "true" if f["session_open"] else "false")
              for f in data["frame_rejections"]]
    bodies = []
    for kind, ok in (("valid", "true"), ("invalid", "false")):
        for b in data["body_grammar"][kind]:
            lit, n = blit(b["text"])
            bodies.append("{%s,%s,%d,%s}" % (cs(b["name"]), lit, n, ok))
    return ("#include \"fixture_types.h\"\n"
            "const MwSession mw_sessions[] = {\n  %s\n};\nconst int MW_SESSION_COUNT = %d;\n"
            "const MwStep mw_steps[] = {\n  %s\n};\nconst int MW_STEP_COUNT = %d;\n"
            "const MwFrame mw_frames[] = {\n  %s\n};\nconst int MW_FRAME_COUNT = %d;\n"
            "const MwBody mw_bodies[] = {\n  %s\n};\nconst int MW_BODY_COUNT = %d;\n"
            "const unsigned mw_principal = %d;\n") % (
        ",\n  ".join(sessions), len(sessions), ",\n  ".join(steps), len(steps), ",\n  ".join(frames), len(frames),
        ",\n  ".join(bodies), len(bodies), data["principal"])


def parity_source(data):
    """The registry-ops parity fixture as C++ data (entities + steps), run by parity_cases.cpp."""
    names = [e["name"] for e in data["entities"]]
    rows = []
    for e in data["entities"]:
        r = e["rtu"]
        rows.append("{%s,%s,%s,%s,%s,%s,%d,%d,%s,%s,%d}" % (
            cs(e["name"]), GTYPE[e["type"]], "true" if "min" in e else "false", num(e.get("min", 0)), num(e.get("max", 0)),
            "true" if e["writable"] else "false", r["address"], r["words"], GWIRE[r["wire"]], GORDER[r["order"]], r["decimals"]))
    steps = []
    for st in data["steps"]:
        idx = names.index(st["entity"]) if st["entity"] in names else -1
        regs = st.get("registers", [])
        steps.append("{%d,%d,%d,%s,%d,{%s},%s}" % (
            0 if st["op"] == "set" else 1, idx, st.get("address", 0), cs(st.get("text", "")), len(regs),
            ",".join(str(r) for r in regs) or "0", PXRESULT[st["result"]]))
    return ("#include \"fixture_types.h\"\n"
            "const PxEntity px_entities[] = {\n  %s\n};\nconst int PX_ENTITY_COUNT = %d;\n"
            "const PxStep px_steps[] = {\n  %s\n};\nconst int PX_STEP_COUNT = %d;\n"
            "const char *px_prefix = %s;\n" % (",\n  ".join(rows), len(rows), ",\n  ".join(steps), len(steps), cs(data["prefix"])))


class CommunicationAdapterTests(unittest.TestCase):
    def test_fixtures_are_wellformed_and_transport_neutral(self):
        mapping = json.loads((FIXTURES / "test_mapping.json").read_text(encoding="utf-8"))
        ids = [s["id"] for s in mapping["signals"]]
        fixtures = load_fixtures()
        self.assertGreaterEqual(len(fixtures), 4)
        for f in fixtures:
            last = -1
            for e in f["timeline"]:
                self.assertGreaterEqual(e["t_ms"], last, f["name"])
                last = e["t_ms"]
            entries_source(f, ids)  # asserts every check names every signal
            for e in f["timeline"]:
                if "mqtt" in e or "rtu" in e:
                    self.assertTrue(e.get("mqtt") and e.get("rtu"),
                                    "%s t=%s: an update must carry both encodings" % (f["name"], e["t_ms"]))

    def test_production_mapping_proposal_is_unassigned(self):
        data = json.loads(PRODUCTION_MAPPING.read_text(encoding="utf-8"))
        self.assertEqual(data["version"], 1)
        self.assertEqual(data["status"], "proposal-unassigned")
        self.assertIsNone(data["mqtt"]["heartbeat_topic"])
        self.assertIsNone(data["modbus_rtu"]["slave_address"])
        self.assertIsNone(data["modbus_rtu"]["bank_base"])
        for s in data["signals"]:
            self.assertIsNone(s["mqtt_topic"], s["id"])
            self.assertIsNone(s["verified_by"], s["id"])

    def test_cpp_adapter_fixtures_and_boundaries(self):
        mapping = json.loads((FIXTURES / "test_mapping.json").read_text(encoding="utf-8"))
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            (tmp / "fixture_data.cpp").write_text(fixture_data(mapping, load_fixtures()), encoding="utf-8")
            (tmp / "parity_data.cpp").write_text(parity_source(json.loads(PARITY.read_text(encoding="utf-8"))), encoding="utf-8")
            (tmp / "manifest_data.cpp").write_text(manifest_source(json.loads(MANIFEST.read_text(encoding="utf-8"))), encoding="utf-8")
            # Run the firmware's event handlers on the host without linking the ESP network stack.
            driver = (COMPONENT / "esp/comm_mqtt_driver.c").read_text(encoding="utf-8")
            view = driver.index("enum { CAB_VIEW_EVENT=")
            view_end = driver.index("\n}\n", driver.index("static void publish_view(", view)) + 3
            start = driver.index("static void session_lost(bool wifi_lost, int reason)\n{")
            end = driver.index("static bool mqtt_create(void)", start)
            (tmp / "mqtt_events.inc").write_text(driver[view:view_end] + driver[start:end], encoding="utf-8")
            cxx = shlex.split(os.environ.get("CXX", "g++"))
            cc = shlex.split(os.environ.get("CC", "cc"))
            incs = ["-I", str(COMPONENT / "include"), "-I", str(GMR / "include"), "-I", str(COMPONENT / "src"), "-I", str(TESTS)]
            sources = sorted(str(p) for p in (COMPONENT / "src").glob("*.cpp"))
            flags = ["-Wall", "-Wextra", "-Werror", "-pedantic", "-fsanitize=undefined", "-fno-sanitize-recover=undefined",
                     "-DHMI_WATER_LIVE=1"]
            units = [(s, cxx + ["-std=c++17", "-fno-exceptions", "-fno-rtti"]) for s in sources]
            # Interpose only the host harness's revision queries for deterministic structural-race tests.
            units.append((str(GMR / "src" / "gmr.cpp"), cxx + ["-std=c++17", "-pthread", "-Dgmr_versions=hmi_test_real_gmr_versions"]))
            units.append((str(GMR / "src" / "gmr_cabinet.cpp"), cxx + ["-std=c++17", "-pthread"]))
            units.append((str(GMR / "src" / "gmr_water.cpp"), cxx + ["-std=c++17", "-pthread"]))
            units += [(str(p), cxx + ["-std=c++17"]) for p in (TESTS / "harness.cpp", TESTS / "cases.cpp", TESTS / "driver_cases.cpp",
                                                               TESTS / "mqtt_cases.cpp",
                                                               TESTS / "gmr_cases.cpp",
                                                               TESTS / "wire_cases.cpp",
                                                               TESTS / "rtu_mapped_cases.cpp",
                                                               TESTS / "mqtt_named_cases.cpp",
                                                               TESTS / "parity_cases.cpp",
                                                               TESTS / "rtu_directory_cases.cpp",
                                                               TESTS / "mqtt_directory_cases.cpp",
                                                               TESTS / "manifest_stage_cases.cpp",
                                                               TESTS / "manifest_wire_cases.cpp",
                                                               TESTS / "rtu_spans_cases.cpp",
                                                               TESTS / "manifest_ingress_cases.cpp",
                                                               TESTS / "rtu_mailbox_cases.cpp",
                                                               TESTS / "energy_live_cases.cpp",
                                                               TESTS / "water_rtu_cases.cpp",
                                                               tmp / "parity_data.cpp",
                                                               tmp / "manifest_data.cpp",
                                                               tmp / "fixture_data.cpp")]
            units.append((str(TESTS / "bridge_consumer.c"), cc + ["-std=c99"]))
            config = COMPONENT.parent / "platform_services/configuration"
            storage = COMPONENT.parent / "bsp/storage"
            incs += ["-I", str(config), "-I", str(storage)]
            for src in (config / "hmi_live_config.c", config / "hmi_record_store.c", storage / "storage_port.c"):
                units.append((str(src), cc + ["-std=c11"]))
            energy = COMPONENT.parent / "application/energy"
            for src in (TESTS / "mqtt_recovery.c", energy / "energy_gmr.c"):
                units.append((str(src), cc + ["-std=c11", "-UNDEBUG", "-I", str(tmp),
                                              "-I", str(COMPONENT / "esp"), "-I", str(energy)]))
            objs = []
            for src, tool in units:
                obj = str(tmp / (Path(src).name + ".o"))
                subprocess.run(tool + flags + incs + ["-c", src, "-o", obj], check=True)
                objs.append(obj)
            exe = str(tmp / "communication_tests")
            subprocess.run(cxx + objs + ["-fsanitize=undefined", "-lm", "-pthread", "-o", exe], check=True)
            # The RTU and MQTT Cabinet cases each own a boot-lifetime global registry.
            for args in ([], ["--mqtt-recovery"]):
                result = subprocess.run([exe, *args], capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stderr)
                print(result.stdout.strip())


if __name__ == "__main__":
    unittest.main()

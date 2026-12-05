"""Self-check of the shared staged-manifest delivery fixture (#71): the manifest body grammar and the frame/session data.
Communication frames opaque bytes (manifest_wire_cases.cpp); the CONFIGURATION decoder will consume the same body cases.
This test keeps the fixture honest now with an independent reference grammar, so the valid bodies really are valid and
every rejection case is rejected for the stated reason class."""
import json
import re
import unittest
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
DATA = json.loads((ROOT / "shared/fixtures/communication/v1/manifest_delivery.json").read_text(encoding="utf-8"))
ID = r"[a-z0-9]+(?:_[a-z0-9]+)*"            # no leading underscore: that namespace is reserved for protocol control names
SCHEMA = re.compile(rf"S;({ID}(?:\.{ID})*);([1-9][0-9]*)")
LABEL = r"[^;=\x00-\x1f\x7f]+"
INSTANCE = re.compile(rf"I;({ID});({LABEL})((?:;{ID}={LABEL})*)")


def body_valid(text):
    """The v1 grammar: LF-terminated S/I records, S first, every I belongs to the latest S; no escaping exists."""
    raw = text.encode("utf-8")
    if not raw or len(raw) > DATA["limits"]["max_manifest_bytes"] or not text.endswith("\n"):
        return False
    seen_schema = False
    for line in text[:-1].split("\n"):
        if SCHEMA.fullmatch(line):
            seen_schema = True
        elif INSTANCE.fullmatch(line) and seen_schema:
            continue
        else:
            return False
    return True


class ManifestFixture(unittest.TestCase):
    def test_valid_bodies_pass_and_invalid_bodies_fail(self):
        for b in DATA["body_grammar"]["valid"]:
            self.assertTrue(body_valid(b["text"]), b["name"])
        for b in DATA["body_grammar"]["invalid"]:
            self.assertFalse(body_valid(b["text"]), b["name"])

    def test_every_fixture_body_fits_the_limits(self):
        for b in DATA["body_grammar"]["valid"] + DATA["body_grammar"]["invalid"]:
            self.assertLessEqual(len(b["text"].encode("utf-8")), DATA["limits"]["max_manifest_bytes"], b["name"])

    def test_sessions_use_the_documented_frames(self):
        for s in DATA["sessions"]:
            raw = s["body"].encode("utf-8")
            self.assertTrue(body_valid(s["body"]), s["name"])
            for st in s["steps"]:
                if "owner" in st:
                    continue
                self.assertRegex(st["reply"], r"^v1;[0-9]+;(begin|chunk|commit|abort);(ok|err;[a-z_]+)$|^v1;[0-9]+;applied;(ok|err;[a-z_]+)$")
                if st["topic"] == "begin" and st["reply"].endswith(";ok"):
                    fields = st["payload"].split(";")
                    self.assertEqual(int(fields[3]), len(raw))
                    wrong_crc_on_purpose = "wrong crc" in s["name"].lower()
                    expected = zlib.crc32(raw) ^ (1 if wrong_crc_on_purpose else 0)
                    self.assertEqual(fields[4], "%08x" % expected, s["name"])
                if st["topic"] == "chunk" and st["reply"].endswith(";ok"):
                    off, data = int(st["payload"].split(";")[2]), bytes.fromhex(st["payload"].split(";")[3])
                    self.assertEqual(raw[off:off + len(data)], data)
                    self.assertLessEqual(len(data), DATA["limits"]["max_chunk_bytes"])

    def test_frames_never_exceed_the_frame_limit_unless_rejected_for_it(self):
        for s in DATA["sessions"]:
            for st in s["steps"]:
                if "payload" in st:
                    self.assertLessEqual(len(st["payload"]), DATA["limits"]["max_frame_bytes"])

    def test_every_rejection_names_its_error(self):
        codes = {"bad_request", "range"}
        for f in DATA["frame_rejections"]:
            m = re.fullmatch(r"v1;[0-9]+;(begin|chunk|commit|abort);err;([a-z_]+)", f["reply"])
            self.assertIsNotNone(m, f["case"] if "case" in f else f)
            self.assertEqual(m.group(1), f["topic"])
            self.assertIn(m.group(2), codes)


if __name__ == "__main__":
    unittest.main()

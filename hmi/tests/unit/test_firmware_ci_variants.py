"""Firmware CI: PRs skip the production build; a manual run still builds it."""
from pathlib import Path
import json
import re
import unittest

import yaml

ROOT = Path(__file__).resolve().parents[3]
WORKFLOW = ROOT / ".github/workflows/ci-hmi-firmware.yml"


class FirmwareCiVariantTests(unittest.TestCase):
    def test_production_only_on_manual_runs(self):
        text = WORKFLOW.read_text(encoding="utf-8")
        match = re.search(r"variant: \$\{\{ github\.event_name == 'workflow_dispatch' && "
                          r"fromJSON\('(\[.*?\])'\) \|\| fromJSON\('(\[.*?\])'\) \}\}", text)
        self.assertIsNotNone(match)
        manual, automatic = (json.loads(group) for group in match.groups())
        self.assertEqual(manual, ["production", "bench", "hwtest", "live", "integration"])
        self.assertEqual(automatic, ["bench", "hwtest", "live", "integration"])
        self.assertIn("workflow_dispatch:", text)

    def test_integration_checks_memory_but_never_uploads(self):
        steps = yaml.safe_load(WORKFLOW.read_text())["jobs"]["firmware"]["steps"]
        uploads = [s for s in steps if s.get("uses", "").startswith("actions/upload-artifact@")]
        self.assertEqual(len(uploads), 2)
        for step in uploads:
            self.assertIn("matrix.variant != 'integration'", step["if"])
        memory, = [s for s in steps if "check_firmware_memory.py" in s.get("run", "")]
        for variant in ("live", "integration"):
            self.assertIn(f"matrix.variant == '{variant}'", memory["if"])

    def test_reference_checks_cover_all_inputs_and_ha_has_no_network(self):
        workflow = yaml.load(WORKFLOW.with_name("ci-hmi.yml").read_text(), Loader=yaml.BaseLoader)
        for event in ("pull_request", "push"):
            paths = workflow["on"][event]["paths"]
            for path in ("ha/**", "tools/**", "shared/**", "hmi/**", "requirements-hmi.txt",
                         ".github/workflows/ci-hmi.yml", ".github/workflows/ci-hmi-firmware.yml"):
                self.assertIn(path, paths)
        steps = workflow["jobs"]["ha-integration"]["steps"]
        test, = [s["run"] for s in steps if "pytest" in s.get("run", "")]
        self.assertIn("--disable-socket", test)
        self.assertIn("ha/tests", test)


if __name__ == "__main__":
    unittest.main()

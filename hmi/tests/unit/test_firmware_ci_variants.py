"""Firmware CI: PRs skip the production build; a manual run still builds it."""
from pathlib import Path
import json
import re
import unittest

ROOT = Path(__file__).resolve().parents[3]
WORKFLOW = ROOT / ".github/workflows/ci-hmi-firmware.yml"


class FirmwareCiVariantTests(unittest.TestCase):
    def test_production_only_on_manual_runs(self):
        text = WORKFLOW.read_text(encoding="utf-8")
        match = re.search(r"variant: \$\{\{ github\.event_name == 'workflow_dispatch' && "
                          r"fromJSON\('(\[.*?\])'\) \|\| fromJSON\('(\[.*?\])'\) \}\}", text)
        self.assertIsNotNone(match)
        manual, automatic = (json.loads(group) for group in match.groups())
        self.assertEqual(manual, ["production", "bench", "hwtest", "live"])
        self.assertEqual(automatic, ["bench", "hwtest", "live"])
        self.assertIn("workflow_dispatch:", text)


if __name__ == "__main__":
    unittest.main()

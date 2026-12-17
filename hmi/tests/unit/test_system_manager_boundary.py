"""Check the real composition root's public surface and direct GMR dependency."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools"))
import check_architecture as architecture


class SystemManagerBoundary(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        components = architecture.discover([architecture.FIRMWARE / "components"])
        cls.manager = components["system_manager"]

    def test_only_startup_header_is_public(self):
        public = [Path(path).name for path in self.manager.files
                  if path.endswith(".h") and architecture.is_public(self.manager, path)]
        self.assertEqual(public, ["system_manager.h"])

    def test_declares_direct_gmr_dependency(self):
        self.assertIn("gmr", self.manager.priv_requires)

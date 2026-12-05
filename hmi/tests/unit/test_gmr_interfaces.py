"""Compile independently usable GMR role contracts in C and C++."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

INCLUDE = Path(__file__).resolve().parents[2] / "firmware/components/gmr/include"


class GmrInterfaceTests(unittest.TestCase):
    def compile_source(self, source, cpp):
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / ("contract.cpp" if cpp else "contract.c")
            p.write_text(source, encoding="utf-8")
            compiler = shlex.split(os.environ.get("CXX" if cpp else "CC", "c++" if cpp else "cc"))
            return subprocess.run(
                compiler + ["-std=c++17" if cpp else "-std=c99", "-Wall", "-Wextra",
                            "-Werror", "-pedantic", "-I", str(INCLUDE), "-fsyntax-only", str(p)],
                capture_output=True, text=True, check=False)

    def test_role_headers_are_self_contained(self):
        symbols = {
            "gmr_data.h": ("gmr_global", "gmr_read", "gmr_write", "gmr_read_batch",
                           "gmr_write_batch", "gmr_read_batch_fenced", "gmr_write_batch_fenced",
                           "gmr_read_logical", "gmr_write_logical",
                           "gmr_changes_since"),
            "gmr_registry.h": ("gmr_versions", "gmr_find", "gmr_describe", "gmr_search",
                               "gmr_find_by_modbus"),
            "gmr_management.h": ("gmr_create", "gmr_destroy", "gmr_storage_bytes",
                                 "gmr_register", "gmr_expire", "gmr_replace_dynamic"),
        }
        for cpp in (False, True):
            for header, functions in symbols.items():
                with self.subTest(header=header, cpp=cpp):
                    body = "".join("(void)&%s;\n" % f for f in functions)
                    result = self.compile_source(
                        '#include "%s"\nint main(void) {\n%s return 0; }\n' % (header, body), cpp)
                    self.assertEqual(result.returncode, 0, result.stderr)
            body = "".join("(void)&%s;\n" % f for fs in symbols.values() for f in fs)
            result = self.compile_source('#include "gmr.h"\nint main(void) {\n%s return 0; }\n' % body, cpp)
            self.assertEqual(result.returncode, 0, result.stderr)

    def test_readers_do_not_get_management_declarations(self):
        for cpp in (False, True):
            for header in ("gmr_data.h", "gmr_registry.h"):
                with self.subTest(header=header, cpp=cpp):
                    result = self.compile_source(
                        '#include "%s"\nint main(void) { (void)&gmr_register; return 0; }\n' % header, cpp)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn("gmr_register", result.stderr)

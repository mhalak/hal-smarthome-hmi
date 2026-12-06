"""Portable early checkpoint/DTC core (#56)."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

DIAG = Path(__file__).resolve().parents[2] / "firmware/components/platform_services/diagnostics"

PRELUDE = r"""
#include "diagnostic_core.h"
#include <assert.h>
#include <string.h>
#define UNUSED __attribute__((unused))

typedef struct { bool clock_ok, notify_ok; uint64_t now; unsigned locks, unlocks, notified; uint32_t last_notified; } fake_t;
UNUSED static bool clock_read(void *c, uint64_t *ms) { fake_t *f = c; *ms = f->now; return f->clock_ok; }
UNUSED static void lock_fn(void *c) { ((fake_t *)c)->locks++; }
UNUSED static void unlock_fn(void *c) { ((fake_t *)c)->unlocks++; }
UNUSED static bool notify_fn(void *c, const hmi_dcore_event_t *e) { fake_t *f = c; f->notified++; f->last_notified = e->id; return f->notify_ok; }
#define CP(n) (0x010000u | (n))
#define DTC(n) (0x058000u | (n))
UNUSED static hmi_dcore_config_t cfg(fake_t *f, hmi_dcore_retained_t *r, hmi_dcore_reset_t reset)
{
    hmi_dcore_config_t c = {0};
    c.clock = clock_read; c.context = f; c.retained = r; c.reset = reset;
    return c;
}
"""


def run(body):
    source = PRELUDE + "int main(void) {\n" + body + "\n return 0; }\n"
    with tempfile.TemporaryDirectory() as tmp:
        src, exe = Path(tmp) / "t.c", Path(tmp) / "t"
        src.write_text(source, encoding="utf-8")
        cc = shlex.split(os.environ.get("CC", "cc"))
        subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic", "-I", str(DIAG / "include"),
                             str(src), str(DIAG / "diagnostic_core.c"), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)


class DiagnosticCoreTests(unittest.TestCase):
    def test_ids_and_init_arguments(self):
        run(r"""
    assert(!hmi_dcore_id_valid(0) && !hmi_dcore_id_valid(0x010000) && !hmi_dcore_id_valid(0x000001));
    assert(!hmi_dcore_id_valid(0x0B0001) && !hmi_dcore_id_valid(0x1010001));
    assert(hmi_dcore_id_valid(0x010001) && hmi_dcore_id_valid(0x0A8001) && hmi_dcore_id_valid(0x01FFFF));
    assert(hmi_dcore_id_kind(0x010001) == HMI_DCORE_CHECKPOINT && hmi_dcore_id_kind(0x018001) == HMI_DCORE_DTC);
    fake_t f = {0}; hmi_dcore_t core; hmi_dcore_config_t c = cfg(&f, NULL, HMI_DCORE_RESET_POWER_ON);
    assert(hmi_dcore_init(NULL, &c) == HMI_DCORE_BAD_ARGUMENT && hmi_dcore_init(&core, NULL) == HMI_DCORE_BAD_ARGUMENT);
    c.lock = lock_fn;
    assert(hmi_dcore_init(&core, &c) == HMI_DCORE_BAD_ARGUMENT);          /* lock without unlock */
    c.lock = NULL; c.reset = 0;
    assert(hmi_dcore_init(&core, &c) == HMI_DCORE_BAD_ARGUMENT);
    c.reset = HMI_DCORE_RESET_UNSUPPORTED + 1;
    assert(hmi_dcore_init(&core, &c) == HMI_DCORE_BAD_ARGUMENT);
    /* an uninitialized core refuses everything */
    hmi_dcore_t raw; memset(&raw, 0, sizeof raw);
    hmi_dcore_dtc_t d[1]; hmi_dcore_event_t e[1]; size_t n; hmi_dcore_previous_t p; hmi_dcore_status_t s;
    assert(hmi_dcore_checkpoint(&raw, CP(1)) == HMI_DCORE_BAD_ARGUMENT && hmi_dcore_report_dtc(&raw, DTC(1), NULL, 0) == HMI_DCORE_BAD_ARGUMENT);
    assert(hmi_dcore_clear_dtc(&raw, DTC(1)) == HMI_DCORE_BAD_ARGUMENT && hmi_dcore_query_active(&raw, d, 1, &n) == HMI_DCORE_BAD_ARGUMENT);
    assert(hmi_dcore_query_events(&raw, e, 1, &n) == HMI_DCORE_BAD_ARGUMENT && hmi_dcore_previous(&raw, &p) == HMI_DCORE_BAD_ARGUMENT);
    assert(hmi_dcore_status(&raw, &s) == HMI_DCORE_BAD_ARGUMENT && hmi_dcore_checkpoint(NULL, CP(1)) == HMI_DCORE_BAD_ARGUMENT);
""")

    def test_checkpoint_rules_and_ordering(self):
        run(r"""
    fake_t f = {.clock_ok = true, .now = 0, .notify_ok = true}; hmi_dcore_t core;
    hmi_dcore_config_t c = cfg(&f, NULL, HMI_DCORE_RESET_POWER_ON); c.notify = notify_fn;
    assert(hmi_dcore_init(&core, &c) == HMI_DCORE_OK);
    assert(hmi_dcore_checkpoint(&core, 0) == HMI_DCORE_BAD_ID);
    assert(hmi_dcore_checkpoint(&core, DTC(1)) == HMI_DCORE_BAD_ID);       /* a DTC id is not a checkpoint */
    assert(hmi_dcore_checkpoint(&core, 0x0C0001) == HMI_DCORE_BAD_ID);
    assert(f.notified == 0);
    assert(hmi_dcore_checkpoint(&core, CP(1)) == HMI_DCORE_OK);
    f.now = 5; assert(hmi_dcore_checkpoint(&core, CP(2)) == HMI_DCORE_OK);
    f.clock_ok = false; f.now = 99; assert(hmi_dcore_checkpoint(&core, CP(3)) == HMI_DCORE_OK);
    hmi_dcore_event_t e[3]; size_t n = 0;
    assert(hmi_dcore_query_events(&core, e, 2, &n) == HMI_DCORE_CAPACITY && n == 3);
    assert(hmi_dcore_query_events(&core, e, 3, &n) == HMI_DCORE_OK && n == 3);
    assert(e[0].id == CP(1) && e[1].id == CP(2) && e[2].id == CP(3));
    assert(e[0].seq == 1 && e[1].seq == 2 && e[2].seq == 3);
    assert(e[0].at.time_known && e[0].at.time_ms == 0);                    /* zero is a real time */
    assert(e[1].at.time_known && e[1].at.time_ms == 5);
    assert(!e[2].at.time_known && e[2].at.time_ms == 0);                   /* failing clock = unknown */
    assert(e[0].kind == HMI_DCORE_CHECKPOINT && e[2].at.boot_id == 1 && f.notified == 3 && f.last_notified == CP(3));
    assert(hmi_dcore_query_events(&core, NULL, 0, &n) == HMI_DCORE_CAPACITY && n == 3);
    assert(hmi_dcore_query_events(&core, e, 3, NULL) == HMI_DCORE_BAD_ARGUMENT);
    assert(hmi_dcore_query_events(&core, NULL, 1, &n) == HMI_DCORE_BAD_ARGUMENT);
    /* no clock at all */
    c.clock = NULL; assert(hmi_dcore_init(&core, &c) == HMI_DCORE_OK);
    assert(hmi_dcore_checkpoint(&core, CP(1)) == HMI_DCORE_OK && hmi_dcore_query_events(&core, e, 3, &n) == HMI_DCORE_OK && !e[0].at.time_known);
""")

    def test_event_ring_overflow_and_notify_failure(self):
        run(r"""
    fake_t f = {.clock_ok = true}; hmi_dcore_t core;
    hmi_dcore_config_t c = cfg(&f, NULL, HMI_DCORE_RESET_POWER_ON); c.notify = notify_fn;   /* notify_ok == false */
    assert(hmi_dcore_init(&core, &c) == HMI_DCORE_OK);
    for (unsigned i = 1; i <= HMI_DCORE_EVENTS + 5; i++) assert(hmi_dcore_checkpoint(&core, CP(i)) == HMI_DCORE_OK);
    hmi_dcore_event_t e[HMI_DCORE_EVENTS]; size_t n = 0; hmi_dcore_status_t s;
    assert(hmi_dcore_query_events(&core, e, HMI_DCORE_EVENTS, &n) == HMI_DCORE_OK && n == HMI_DCORE_EVENTS);
    assert(e[0].id == CP(6) && e[HMI_DCORE_EVENTS - 1].id == CP(HMI_DCORE_EVENTS + 5));   /* oldest dropped, order kept */
    assert(e[0].seq == 6 && e[HMI_DCORE_EVENTS - 1].seq == HMI_DCORE_EVENTS + 5);
    assert(hmi_dcore_status(&core, &s) == HMI_DCORE_OK && s.overwritten_events == 5 && s.notify_failures == HMI_DCORE_EVENTS + 5);
    assert(hmi_dcore_status(&core, NULL) == HMI_DCORE_BAD_ARGUMENT && s.boot_id == 1);
    hmi_dcore_previous_t p; assert(hmi_dcore_previous(&core, NULL) == HMI_DCORE_BAD_ARGUMENT && hmi_dcore_previous(&core, &p) == HMI_DCORE_OK);
""")

    def test_dtc_dedup_context_clear_history_capacity(self):
        run(r"""
    fake_t f = {.clock_ok = true, .now = 10}; hmi_dcore_t core;
    hmi_dcore_config_t c = cfg(&f, NULL, HMI_DCORE_RESET_POWER_ON); assert(hmi_dcore_init(&core, &c) == HMI_DCORE_OK);
    const uint8_t ctx[3] = {1, 2, 3}, big[13] = {0};
    assert(hmi_dcore_report_dtc(&core, 0, NULL, 0) == HMI_DCORE_BAD_ID);
    assert(hmi_dcore_report_dtc(&core, CP(1), NULL, 0) == HMI_DCORE_BAD_ID);
    assert(hmi_dcore_report_dtc(&core, DTC(1), big, 13) == HMI_DCORE_BAD_ARGUMENT);
    assert(hmi_dcore_report_dtc(&core, DTC(1), NULL, 2) == HMI_DCORE_BAD_ARGUMENT);
    assert(hmi_dcore_clear_dtc(&core, 0) == HMI_DCORE_BAD_ID && hmi_dcore_clear_dtc(&core, CP(1)) == HMI_DCORE_BAD_ID);
    assert(hmi_dcore_clear_dtc(&core, DTC(1)) == HMI_DCORE_NOT_FOUND);
    assert(hmi_dcore_report_dtc(&core, DTC(1), ctx, 3) == HMI_DCORE_OK);
    f.now = 20; assert(hmi_dcore_report_dtc(&core, DTC(1), NULL, 0) == HMI_DCORE_OK);   /* repeat: same entry */
    f.now = 30; f.clock_ok = false; assert(hmi_dcore_report_dtc(&core, DTC(1), ctx, 1) == HMI_DCORE_OK);
    hmi_dcore_dtc_t d[HMI_DCORE_DTCS + 1]; size_t n = 0;
    assert(hmi_dcore_query_active(&core, d, 1, &n) == HMI_DCORE_OK && n == 1);
    assert(d[0].id == DTC(1) && d[0].count == 3 && d[0].active);
    assert(d[0].first.time_known && d[0].first.time_ms == 10 && !d[0].last.time_known && d[0].last.boot_id == 1);
    assert(d[0].context_length == 1 && d[0].context[0] == 1 && d[0].context[1] == 0);   /* last context only, zero padded */
    assert(hmi_dcore_clear_dtc(&core, DTC(1)) == HMI_DCORE_OK && hmi_dcore_clear_dtc(&core, DTC(1)) == HMI_DCORE_NOT_FOUND);
    assert(hmi_dcore_query_active(&core, d, 1, &n) == HMI_DCORE_OK && n == 0);
    assert(hmi_dcore_query_history(&core, d, 1, &n) == HMI_DCORE_OK && n == 1 && !d[0].active && d[0].count == 3);
    f.clock_ok = true; f.now = 40; assert(hmi_dcore_report_dtc(&core, DTC(1), NULL, 0) == HMI_DCORE_OK);   /* reoccurs */
    assert(hmi_dcore_query_history(&core, d, 1, &n) == HMI_DCORE_OK && d[0].active && d[0].count == 4 && d[0].first.time_ms == 10 && d[0].last.time_ms == 40);
    for (unsigned i = 2; i <= HMI_DCORE_DTCS; i++) assert(hmi_dcore_report_dtc(&core, DTC(i), NULL, 0) == HMI_DCORE_OK);
    assert(hmi_dcore_report_dtc(&core, DTC(99), NULL, 0) == HMI_DCORE_CAPACITY);
    assert(hmi_dcore_report_dtc(&core, DTC(2), NULL, 0) == HMI_DCORE_OK);   /* known ids still work when full */
    hmi_dcore_status_t s; assert(hmi_dcore_status(&core, &s) == HMI_DCORE_OK && s.dropped_dtcs == 1);
    assert(hmi_dcore_query_history(&core, d, HMI_DCORE_DTCS - 1, &n) == HMI_DCORE_CAPACITY && n == HMI_DCORE_DTCS);
    assert(hmi_dcore_query_history(&core, d, HMI_DCORE_DTCS, &n) == HMI_DCORE_OK && d[0].id == DTC(1) && d[HMI_DCORE_DTCS - 1].id == DTC(HMI_DCORE_DTCS));
    assert(hmi_dcore_query_active(&core, NULL, 1, &n) == HMI_DCORE_BAD_ARGUMENT && hmi_dcore_query_active(&core, d, 1, NULL) == HMI_DCORE_BAD_ARGUMENT);
    assert(hmi_dcore_query_active(&core, NULL, 0, &n) == HMI_DCORE_CAPACITY && n == HMI_DCORE_DTCS);
""")

    def test_counters_saturate(self):
        run(r"""
    fake_t f = {.clock_ok = true}; hmi_dcore_t core; hmi_dcore_config_t c = cfg(&f, NULL, HMI_DCORE_RESET_POWER_ON);
    assert(hmi_dcore_init(&core, &c) == HMI_DCORE_OK);
    assert(hmi_dcore_report_dtc(&core, DTC(1), NULL, 0) == HMI_DCORE_OK);
    core.dtcs[0].count = UINT32_MAX; core.seq = UINT32_MAX;
    core.status.overwritten_events = UINT32_MAX; core.status.dropped_dtcs = UINT32_MAX; core.status.notify_failures = UINT32_MAX;
    assert(hmi_dcore_report_dtc(&core, DTC(1), NULL, 0) == HMI_DCORE_OK && core.dtcs[0].count == UINT32_MAX && core.seq == UINT32_MAX);
    core.event_count = HMI_DCORE_EVENTS; core.dtc_count = HMI_DCORE_DTCS;
    assert(hmi_dcore_checkpoint(&core, CP(1)) == HMI_DCORE_OK && core.status.overwritten_events == UINT32_MAX);
    assert(hmi_dcore_report_dtc(&core, DTC(0x7000), NULL, 0) == HMI_DCORE_CAPACITY && core.status.dropped_dtcs == UINT32_MAX);
    core.config.notify = notify_fn; core.config.retained = NULL;
    assert(hmi_dcore_checkpoint(&core, CP(2)) == HMI_DCORE_OK && core.status.notify_failures == UINT32_MAX);
""")

    def test_lock_hooks_balanced(self):
        run(r"""
    fake_t f = {.clock_ok = true}; hmi_dcore_t core; hmi_dcore_config_t c = cfg(&f, NULL, HMI_DCORE_RESET_POWER_ON);
    c.lock = lock_fn; c.unlock = unlock_fn; assert(hmi_dcore_init(&core, &c) == HMI_DCORE_OK);
    hmi_dcore_dtc_t d[2]; hmi_dcore_event_t e[4]; size_t n; hmi_dcore_previous_t p; hmi_dcore_status_t s;
    assert(hmi_dcore_checkpoint(&core, CP(1)) == HMI_DCORE_OK && hmi_dcore_report_dtc(&core, DTC(1), NULL, 0) == HMI_DCORE_OK);
    assert(hmi_dcore_clear_dtc(&core, DTC(1)) == HMI_DCORE_OK && hmi_dcore_clear_dtc(&core, DTC(1)) == HMI_DCORE_NOT_FOUND);
    assert(hmi_dcore_report_dtc(&core, DTC(1), NULL, 0) == HMI_DCORE_OK);
    assert(hmi_dcore_query_active(&core, d, 2, &n) == HMI_DCORE_OK && hmi_dcore_query_history(&core, d, 2, &n) == HMI_DCORE_OK);
    assert(hmi_dcore_query_events(&core, e, 4, &n) == HMI_DCORE_OK && n == 3);
    assert(hmi_dcore_previous(&core, &p) == HMI_DCORE_OK && hmi_dcore_status(&core, &s) == HMI_DCORE_OK);
    assert(hmi_dcore_query_events(&core, e, 1, &n) == HMI_DCORE_CAPACITY);
    assert(f.locks == f.unlocks && f.locks == 11);
""")

    def test_retained_breadcrumb_across_resets(self):
        run(r"""
    fake_t f = {.clock_ok = true}; hmi_dcore_t core; hmi_dcore_retained_t ram; hmi_dcore_previous_t p;
    memset(&ram, 0xA5, sizeof ram);                                         /* power-on garbage must be ignored */
    hmi_dcore_config_t c = cfg(&f, &ram, HMI_DCORE_RESET_POWER_ON);
    assert(hmi_dcore_init(&core, &c) == HMI_DCORE_OK && hmi_dcore_previous(&core, &p) == HMI_DCORE_OK);
    assert(p.state == HMI_DCORE_PREVIOUS_NONE && p.reset == HMI_DCORE_RESET_POWER_ON && core.boot_id == 1);
    assert(hmi_dcore_checkpoint(&core, CP(1)) == HMI_DCORE_OK && hmi_dcore_checkpoint(&core, CP(7)) == HMI_DCORE_OK);
    assert(hmi_dcore_report_dtc(&core, DTC(1), NULL, 0) == HMI_DCORE_OK);   /* a DTC is not a checkpoint */
    /* watchdog reset: the record from boot 1 is intact */
    c.reset = HMI_DCORE_RESET_WATCHDOG;
    assert(hmi_dcore_init(&core, &c) == HMI_DCORE_OK && hmi_dcore_previous(&core, &p) == HMI_DCORE_OK);
    assert(p.state == HMI_DCORE_PREVIOUS_VALID && p.reset == HMI_DCORE_RESET_WATCHDOG && p.boot_id == 1);
    assert(p.last_checkpoint == CP(7) && p.checkpoint_count == 2 && core.boot_id == 2);
    assert(core.event_count == 0 && core.dtc_count == 0);                   /* volatile state starts empty */
    /* a boot that never reached a checkpoint */
    assert(hmi_dcore_init(&core, &c) == HMI_DCORE_OK && hmi_dcore_previous(&core, &p) == HMI_DCORE_OK);
    assert(p.state == HMI_DCORE_PREVIOUS_VALID && p.boot_id == 2 && p.last_checkpoint == 0 && p.checkpoint_count == 0 && core.boot_id == 3);
    /* each field is covered by the integrity check */
    for (int field = 0; field < 6; field++) {
        assert(hmi_dcore_init(&core, &c) == HMI_DCORE_OK);
        assert(hmi_dcore_checkpoint(&core, CP(3)) == HMI_DCORE_OK);
        uint32_t *w = (uint32_t *)&ram; w[field] ^= 1u;
        c.reset = HMI_DCORE_RESET_PANIC;
        assert(hmi_dcore_init(&core, &c) == HMI_DCORE_OK && hmi_dcore_previous(&core, &p) == HMI_DCORE_OK);
        assert(p.state == HMI_DCORE_PREVIOUS_CORRUPT && p.boot_id == 0 && p.last_checkpoint == 0 && core.boot_id == 1);
    }
    /* unsupported reset or no region: reported as such, never as valid */
    c.reset = HMI_DCORE_RESET_UNSUPPORTED;
    assert(hmi_dcore_init(&core, &c) == HMI_DCORE_OK && hmi_dcore_previous(&core, &p) == HMI_DCORE_OK && p.state == HMI_DCORE_PREVIOUS_UNSUPPORTED);
    c.reset = HMI_DCORE_RESET_SOFTWARE; c.retained = NULL;
    assert(hmi_dcore_init(&core, &c) == HMI_DCORE_OK && hmi_dcore_previous(&core, &p) == HMI_DCORE_OK && p.state == HMI_DCORE_PREVIOUS_UNSUPPORTED);
    assert(hmi_dcore_checkpoint(&core, CP(1)) == HMI_DCORE_OK);              /* works without a region */
    /* brownout with a good record, and boot id saturation */
    c.retained = &ram; c.reset = HMI_DCORE_RESET_POWER_ON; assert(hmi_dcore_init(&core, &c) == HMI_DCORE_OK);
    ram.boot_id = UINT32_MAX; ram.checksum = 0;
    c.reset = HMI_DCORE_RESET_BROWNOUT; assert(hmi_dcore_init(&core, &c) == HMI_DCORE_OK && hmi_dcore_previous(&core, &p) == HMI_DCORE_OK && p.state == HMI_DCORE_PREVIOUS_CORRUPT);
    c.reset = HMI_DCORE_RESET_POWER_ON; assert(hmi_dcore_init(&core, &c) == HMI_DCORE_OK);
    core.boot_id = UINT32_MAX; ram.boot_id = UINT32_MAX; ram.checksum = 0;
    c.reset = HMI_DCORE_RESET_SOFTWARE;
    assert(hmi_dcore_init(&core, &c) == HMI_DCORE_OK && core.boot_id == 1);
    /* checkpoint count saturates */
    c.reset = HMI_DCORE_RESET_POWER_ON; assert(hmi_dcore_init(&core, &c) == HMI_DCORE_OK);
    ram.checkpoint_count = UINT32_MAX;
    assert(hmi_dcore_checkpoint(&core, CP(1)) == HMI_DCORE_OK && ram.checkpoint_count == UINT32_MAX);
""")

    def test_no_dependency_on_console_or_other_services(self):
        banned = ("logger", "esp_", "gmr", "stdio", "stdlib", "nvs", "freertos", "bsp", "graphics")
        for name in ("include/diagnostic_core.h", "diagnostic_core.c"):
            text = (DIAG / name).read_text(encoding="utf-8")
            includes = [line.lower() for line in text.splitlines() if line.startswith("#include")]
            for line in includes:
                for word in banned:
                    self.assertNotIn(word, line, f"{name}: {line}")
            for call in ("malloc(", "calloc(", "free(", "printf("):
                self.assertNotIn(call, text, f"{name}: {call}")


if __name__ == "__main__":
    unittest.main()

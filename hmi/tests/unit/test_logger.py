"""Portable early logger contract."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

LOGGER = Path(__file__).resolve().parents[2] / "firmware/components/platform_services/logger"


class LoggerTests(unittest.TestCase):
    def test_bounded_records_and_sink(self):
        source = r"""
#include "logger.h"
#include <assert.h>
#include <string.h>

typedef struct {
    hmi_log_record_t last;
    unsigned calls, clocks;
    bool sink_ok, clock_ok;
    uint64_t now;
} fake_t;

static bool sink(void *ctx, const hmi_log_record_t *record)
{
    fake_t *f = ctx;
    f->last = *record;
    f->calls++;
    return f->sink_ok;
}

static bool clock_read(void *ctx, uint64_t *ms)
{
    fake_t *f = ctx;
    f->clocks++;
    *ms = f->now;
    return f->clock_ok;
}

int main(void)
{
    fake_t f = {.sink_ok = true, .clock_ok = true};
    hmi_logger_t log = {0};
    assert(!logger_init(NULL, sink, clock_read, &f, HMI_LOG_INFO));
    assert(!logger_init(&log, NULL, clock_read, &f, HMI_LOG_INFO));
    assert(!logger_init(&log, sink, clock_read, &f, 0));
    assert(!logger_init(&log, sink, clock_read, &f, 99));
    assert(logger_write(&log, HMI_LOG_INFO, 1, "before init") == HMI_LOG_INVALID);
    assert(logger_init(&log, sink, clock_read, &f, HMI_LOG_INFO));
    assert(logger_write(NULL, HMI_LOG_INFO, 1, "x") == HMI_LOG_INVALID);
    assert(logger_write(&log, 0, 1, "x") == HMI_LOG_INVALID);
    assert(logger_write(&log, 99, 1, "x") == HMI_LOG_INVALID);
    assert(logger_write(&log, HMI_LOG_INFO, 0, "x") == HMI_LOG_INVALID);
    assert(logger_write(&log, HMI_LOG_INFO, 1, NULL) == HMI_LOG_INVALID);
    assert(logger_write(&log, HMI_LOG_INFO, 1, "") == HMI_LOG_INVALID);
    assert(logger_write(&log, HMI_LOG_DEBUG, 1, "filtered") == HMI_LOG_FILTERED);
    assert(f.calls == 0 && f.clocks == 0);
    assert(logger_write(&log, HMI_LOG_INFO, 1, "boot %s %n") == HMI_LOG_WRITTEN);
    assert(f.calls == 1 && f.clocks == 1);
    assert(f.last.level == HMI_LOG_INFO && f.last.component == 1);
    assert(f.last.timestamp_known && f.last.timestamp_ms == 0);
    assert(!strcmp(f.last.text, "boot %s %n") && !f.last.truncated);
    char long_text[HMI_LOG_TEXT_CAP + 1];
    memset(long_text, 'a', sizeof(long_text));
    long_text[HMI_LOG_TEXT_CAP - 1] = '\0';
    f.now = 42;
    assert(logger_write(&log, HMI_LOG_WARNING, 255, long_text) == HMI_LOG_WRITTEN);
    assert(!f.last.truncated && f.last.timestamp_ms == 42);
    long_text[HMI_LOG_TEXT_CAP - 1] = 'a';
    long_text[HMI_LOG_TEXT_CAP] = '\0';
    assert(logger_write(&log, HMI_LOG_ERROR, 2, long_text) == HMI_LOG_WRITTEN);
    assert(f.last.truncated && strlen(f.last.text) == HMI_LOG_TEXT_CAP - 1);
    f.clock_ok = false;
    assert(logger_write(&log, HMI_LOG_ERROR, 2, "clock unavailable") == HMI_LOG_WRITTEN);
    assert(!f.last.timestamp_known && f.last.timestamp_ms == 0);
    f.sink_ok = false;
    assert(logger_write(&log, HMI_LOG_ERROR, 2, "sink failed") == HMI_LOG_SINK_ERROR);
    f.sink_ok = true;
    assert(logger_init(&log, sink, NULL, &f, HMI_LOG_DEBUG));
    assert(logger_write(&log, HMI_LOG_DEBUG, 2, "no clock") == HMI_LOG_WRITTEN);
    assert(!f.last.timestamp_known && f.last.timestamp_ms == 0);
    assert(f.calls == 6 && f.clocks == 5);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "test.c"
            exe = Path(tmp) / "test"
            src.write_text(source, encoding="utf-8")
            cc = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic",
                                 "-I", str(LOGGER / "include"), str(src),
                                 str(LOGGER / "logger.c"), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)


    def test_startup_order_with_console_stub(self):
        source = r"""
#include "logger.h"
#include "diagnostics_manager.h"
#include "diagnostic_core_esp.h"
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static unsigned phase, log_count;
static int last_level;
static int64_t clock_us = 123000;
static char buffer[200];
int64_t esp_timer_get_time(void) { return clock_us; }
void fake_log(int level, const char *tag, const char *format, ...)
{
    assert(!strcmp(tag, "hmi"));
    last_level = level;
    va_list args;
    va_start(args, format);
    vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    ++log_count;
    if (phase == 2) {
        /* The previous-run line comes from the composition root; power-on means nothing was retained. */
        assert(level == 2 && !strcmp(buffer, "group=09 Previous run: state=0 reset=1 boot=0 last_checkpoint=0x000000"));
        phase = 3;
    } else if (phase == 1) {
        assert(level == 2 && !strcmp(buffer, "group=0a Logger initialized"));
        phase = 2;
    }
}
static hmi_dcore_t test_core;
void diagnostic_core_early_init(void)
{
    assert(phase == 1);   /* after Logger and Diagnostics, before the first application output */
    hmi_dcore_config_t config = {0};
    config.reset = HMI_DCORE_RESET_POWER_ON;
    assert(hmi_dcore_init(&test_core, &config) == HMI_DCORE_OK);
}
hmi_dcore_t *diagnostic_core_global(void) { return &test_core; }
hmi_diagnostics_t *diagnostics_global(void)
{
    assert(phase == 0 && logger_global()->sink != NULL);
    phase = 1;
    return NULL;
}
void system_manager_start(void)
{
    assert(phase == 3);
    phase = 4;
}
void app_main(void);
int main(void)
{
    assert(logger_write(logger_global(), HMI_LOG_INFO, 1, "too early") == HMI_LOG_INVALID);
    app_main();
    assert(phase == 4 && log_count == 2);
    assert(logger_write(logger_global(), HMI_LOG_DEBUG, 2, "debug") == HMI_LOG_WRITTEN);
    assert(last_level == 1);
    clock_us = -1;
    assert(logger_write(logger_global(), HMI_LOG_WARNING, 3, "warning") == HMI_LOG_WRITTEN);
    assert(last_level == 3);
    assert(logger_write(logger_global(), HMI_LOG_ERROR, 4, "error %n") == HMI_LOG_WRITTEN);
    assert(last_level == 4 && !strcmp(buffer, "group=04 error %n"));
    char text[HMI_LOG_TEXT_CAP + 1];
    memset(text, 'x', HMI_LOG_TEXT_CAP);
    text[HMI_LOG_TEXT_CAP] = 0;
    assert(logger_write(logger_global(), HMI_LOG_INFO, 1, text) == HMI_LOG_WRITTEN);
    assert(strstr(buffer, " [truncated]"));
    assert(log_count == 6);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            src = base / "test.c"
            exe = base / "test"
            src.write_text(source, encoding="utf-8")
            (base / "esp_timer.h").write_text("#include <stdint.h>\nint64_t esp_timer_get_time(void);\n")
            (base / "esp_log.h").write_text(
                "void fake_log(int level, const char *tag, const char *format, ...);\n"
                + "".join(f"#define ESP_LOG{letter}(...) fake_log({level}, __VA_ARGS__)\n"
                          for level, letter in enumerate("DIWE", 1)))
            (base / "system_manager.h").write_text("void system_manager_start(void);\n")
            cc = shlex.split(os.environ.get("CC", "cc"))
            subprocess.run(cc + ["-std=c11", "-Wall", "-Wextra", "-Werror", "-pedantic",
                                 "-I", str(base), "-I", str(LOGGER / "include"),
                                 "-I", str(LOGGER.parent / "diagnostics/include"),
                                 str(src), str(LOGGER / "logger.c"),
                                 str(LOGGER / "logger_esp.c"),
                                 str(LOGGER.parent / "diagnostics/diagnostic_core.c"),
                                 str(LOGGER.parents[2] / "main/main.c"),
                                 "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)

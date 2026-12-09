"""UTC trust from SNTP in the ESP time port, with a fake ESP-IDF API (#100)."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
import unittest

TIME = Path(__file__).resolve().parents[2] / "firmware/components/bsp/time"

FAKES = {
    "esp_timer.h": "#include <stdint.h>\nint64_t esp_timer_get_time(void);\n",
    "esp_netif.h": "typedef int esp_err_t;\nenum { ESP_OK, ESP_FAIL };\nesp_err_t esp_netif_init(void);\n",
    "esp_netif_sntp.h": r"""
#include <sys/time.h>
typedef void (*esp_sntp_time_cb_t)(struct timeval *tv);
typedef struct { const char *servers[1]; esp_sntp_time_cb_t sync_cb; } esp_sntp_config_t;
#define ESP_NETIF_SNTP_DEFAULT_CONFIG(server) {.servers={server},.sync_cb=0}
esp_err_t esp_netif_sntp_init(const esp_sntp_config_t *config);
""",
}

TEST = r"""
#include "hmi_time_port.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include <assert.h>
#include <string.h>
static unsigned netif_inits,sntp_inits;
static esp_err_t netif_status,sntp_status;
static esp_sntp_config_t seen;
int64_t esp_timer_get_time(void){return 0;}
esp_err_t esp_netif_init(void){netif_inits++;return netif_status;}
esp_err_t esp_netif_sntp_init(const esp_sntp_config_t *c){sntp_inits++;seen=*c;return sntp_status;}
int main(void){
    /* No server configured: nothing starts, UTC never trusted. */
    assert(!hmi_time_sync_start(NULL)&&!hmi_time_sync_start("")&&!netif_inits&&!sntp_inits);
    assert(!hmi_time_utc_trusted());
    /* A failed start can be retried. */
    netif_status=ESP_FAIL;
    assert(!hmi_time_sync_start("pool.ntp.org")&&netif_inits==1&&!sntp_inits);
    netif_status=ESP_OK;sntp_status=ESP_FAIL;
    assert(!hmi_time_sync_start("pool.ntp.org")&&sntp_inits==1);
    sntp_status=ESP_OK;
    assert(hmi_time_sync_start("pool.ntp.org")&&sntp_inits==2);
    assert(!strcmp(seen.servers[0],"pool.ntp.org")&&seen.sync_cb);
    /* Started once; later calls do nothing. */
    assert(hmi_time_sync_start("other")&&sntp_inits==2);
    /* Trusted only once SNTP has set the clock, then for the rest of the run. */
    assert(!hmi_time_utc_trusted());
    struct timeval tv={1800000000,0};
    seen.sync_cb(&tv);
    assert(hmi_time_utc_trusted()&&hmi_time_utc_trusted());
    return 0;
}
"""


class TimeSyncTests(unittest.TestCase):
    def test_utc_is_trusted_only_after_sntp_sync(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for name, text in FAKES.items():
                (root / name).write_text(text)
            src, exe = root / "test.c", root / "test"
            src.write_text(TEST)
            subprocess.run(shlex.split(os.environ.get("CC", "cc")) +
                ["-std=c11", "-Wall", "-Wextra", "-Werror",
                 "-I", str(root), "-I", str(TIME), str(src), str(TIME / "time_esp.c"),
                 str(TIME / "time_port.c"), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    unittest.main()

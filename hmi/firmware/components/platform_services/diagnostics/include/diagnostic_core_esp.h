#ifndef HMI_DIAGNOSTIC_CORE_ESP_H
#define HMI_DIAGNOSTIC_CORE_ESP_H
#include "diagnostic_core.h"

#ifdef __cplusplus
extern "C" {
#endif
/* ESP-IDF adapter of the portable core (target only). Call once from app_main, right after the early Logger and
 * before System Manager. The retained record lives in RTC no-init memory; which reset reasons preserve it is mapped
 * conservatively (power-on, software, panic, watchdog, brownout) and is a hardware check, not a host-tested claim. */
void diagnostic_core_early_init(void);
/* The firmware-lifetime instance. Before early init it is an unready core that refuses every operation. */
hmi_dcore_t *diagnostic_core_global(void);
#ifdef __cplusplus
}
#endif
#endif

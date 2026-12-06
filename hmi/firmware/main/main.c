#include <stdio.h>

#include "diagnostic_core_esp.h"
#include "diagnostic_ids.h"
#include "diagnostics_manager.h"
#include "logger.h"
#include "system_manager.h"

void app_main(void)
{
    logger_early_init();
    (void)diagnostics_global();
    diagnostic_core_early_init();
    (void)logger_write(logger_global(), HMI_LOG_INFO, 0x0A, "Logger initialized");
    hmi_dcore_t *core = diagnostic_core_global();
    (void)hmi_dcore_checkpoint(core, HMI_DID_APP_ENTRY);
    hmi_dcore_previous_t previous;
    if (hmi_dcore_previous(core, &previous) == HMI_DCORE_OK) {
        char text[96];
        (void)snprintf(text, sizeof text, "Previous run: state=%d reset=%d boot=%lu last_checkpoint=0x%06lx",
                       (int)previous.state, (int)previous.reset, (unsigned long)previous.boot_id,
                       (unsigned long)previous.last_checkpoint);
        (void)logger_write(logger_global(), HMI_LOG_INFO, 0x09, text);
    }
    system_manager_start();
}

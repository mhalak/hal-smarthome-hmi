#include "logger.h"
#include "diagnostics_manager.h"
#include "system_manager.h"

void app_main(void)
{
    logger_early_init();
    (void)logger_write(logger_global(), HMI_LOG_INFO, 0x0A, "Logger initialized");
    (void)diagnostics_global();
    system_manager_start();
}

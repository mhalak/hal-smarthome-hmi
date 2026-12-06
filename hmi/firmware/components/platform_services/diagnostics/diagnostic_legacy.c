#include "diagnostic_legacy.h"

#include <stddef.h>

#include "diagnostic_ids.h"

static const struct { hmi_diag_source_t source; uint32_t code; uint32_t id; } kMap[] = {
    {HMI_DIAG_SYSTEM, 4u, HMI_DID_SYS_DIAG_TASK_UNAVAILABLE},
    {HMI_DIAG_GRAPHICS, 1u, HMI_DID_GFX_START_FAILED},
    {HMI_DIAG_REGISTRY, 1u, HMI_DID_GMR_BOOTSTRAP_FAILED},
    {HMI_DIAG_COMMUNICATION, 1u, HMI_DID_COMM_START_FAILED},
    {HMI_DIAG_COMMUNICATION, 2u, HMI_DID_COMM_SOURCE_LOST},
    {HMI_DIAG_COMMUNICATION, 3u, HMI_DID_COMM_DIRECTORY_LAYOUT_FAULT},
    {HMI_DIAG_CONFIGURATION, 1u, HMI_DID_CFG_BOOT_FAILED},
};

uint32_t hmi_dcore_legacy_id(hmi_diag_source_t source, uint32_t code)
{
    for (size_t i = 0; i < sizeof kMap / sizeof kMap[0]; i++)
        if (kMap[i].source == source && kMap[i].code == code) return kMap[i].id;
    return 0;
}

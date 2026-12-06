#ifndef HMI_DIAGNOSTIC_IDS_H
#define HMI_DIAGNOSTIC_IDS_H
/* Stable diagnostic identifiers. Mirrors hmi/firmware/architecture/diagnostic_ids.json; a unit test keeps the two
   identical in both directions. Add entries to the catalog first. */
enum {
    HMI_DID_SYS_STARTUP_BEGIN = 0x010001,
    HMI_DID_SYS_GRAPHICS_START = 0x010002,
    HMI_DID_SYS_STARTUP_COMPLETE = 0x010003,
    HMI_DID_APP_ENTRY = 0x080001,
    HMI_DID_SYS_DIAG_TASK_UNAVAILABLE = 0x018001,
    HMI_DID_GFX_START_FAILED = 0x038001,
    HMI_DID_GMR_BOOTSTRAP_FAILED = 0x048001,
    HMI_DID_COMM_START_FAILED = 0x058001,
    HMI_DID_COMM_SOURCE_LOST = 0x058002,
    HMI_DID_COMM_DIRECTORY_LAYOUT_FAULT = 0x058003,
    HMI_DID_CFG_BOOT_FAILED = 0x068001,
};
#endif

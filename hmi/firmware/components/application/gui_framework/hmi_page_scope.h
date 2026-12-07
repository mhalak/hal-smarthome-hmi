#pragma once

/* Include sdkconfig.h before this header. Page indices stay contiguous
 * in both navigation and the host preview, regardless of opt-in pages. */
enum {
    ENERGY_PAGE = 0,
#if CONFIG_HMI_ENABLE_WATER
    WATER_PAGE,
#endif
#if CONFIG_HMI_ENABLE_HEATING
    HEATING_PAGE,
#endif
#if CONFIG_HMI_ENABLE_VRF
    VRF_PAGE,
#endif
    CABINET_PAGE,
    DIAGNOSTICS_PAGE,
    VIEW_COUNT
};

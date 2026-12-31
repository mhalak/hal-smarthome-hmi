#pragma once
#include "communication_water.h"

#if HMI_WATER_LIVE
namespace smarthome {
namespace detail {
/* Use only after address, function, length and CRC checks. Each group has
 * its own order and deadline. Energy traffic cannot refresh Water. */
struct WaterRtu {
    uint64_t received[GMR_WATER_SECTIONS]{};
    uint16_t sequence[GMR_WATER_SECTIONS]{};
    uint8_t accept(uint64_t now,uint16_t address,const uint16_t *words,unsigned count);
};
}
}
#endif

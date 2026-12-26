#include "gmr_water.h"
#include <mutex>
namespace {
std::mutex guard;
gmr_water_t current{};
bool disconnected;
uint32_t last_manual_session;
bool manual_available(const gmr_water_t &w)
{
    return w.relay==GMR_RELAY_ON ? gmr_water_can_stop(&w) : gmr_water_manual_on(&w);
}
}
void gmr_water_store(const gmr_water_t *sample,uint64_t now_ms)
{
    std::lock_guard<std::mutex> lock(guard);
    const auto revision=current.revision+1;
    // A gap can start and end between two GUI ticks. A normal renewal of
    // permission for the same action must leave a continuous press intact.
    const bool continuous=sample && !disconnected && current.manual_session &&
        sample->relay==current.relay && gmr_water_control_fresh(&current,now_ms);
    current=sample?*sample:gmr_water_t{};
    current.state=sample?GMR_WATER_LIVE:GMR_WATER_INVALID;
    current.revision=revision;
    current.received_ms=now_ms;
    current.manual_session=0;
    if(sample && manual_available(current)){
        if(!continuous && ++last_manual_session==0)++last_manual_session;
        current.manual_session=last_manual_session;
    }
    disconnected=false;
}
void gmr_water_disconnect(void)
{
    std::lock_guard<std::mutex> lock(guard);
    disconnected=true;
    ++current.revision;
}

static gmr_water_t unavailable(gmr_water_state_t state)
{
    gmr_water_t empty{};
    empty.state=state;
    empty.revision=current.revision;
    return empty;
}

gmr_water_t gmr_water_read(uint64_t now_ms)
{
    std::lock_guard<std::mutex> lock(guard);
    if(disconnected)return unavailable(GMR_WATER_INVALID);
    if(current.state==GMR_WATER_LIVE &&
       (now_ms<current.received_ms || now_ms-current.received_ms>=30000))
        return unavailable(GMR_WATER_STALE);
    return current;
}

gmr_water_t gmr_water_display_read(uint64_t now_ms)
{
    std::lock_guard<std::mutex> lock(guard);
    if(current.state!=GMR_WATER_LIVE)return current;
    if(now_ms<current.received_ms || now_ms-current.received_ms>60000)
        return unavailable(GMR_WATER_STALE);
    if(!disconnected && gmr_water_control_fresh(&current,now_ms))return current;
    gmr_water_t held=current;
    held.state=GMR_WATER_HELD;
    held.manual_session=0;
    held.relay=GMR_RELAY_UNKNOWN;
    held.position=GMR_VALVE_UNKNOWN;
    held.leak=held.group_leak=GMR_WATER_UNKNOWN;
    held.protection=GMR_PROTECTION_UNKNOWN;
    held.gateway={};
    held.softener.status=GMR_SOFT_NO_STATUS;
    return held;
}

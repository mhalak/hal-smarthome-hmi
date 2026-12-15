#include "gmr_water.h"
#include <mutex>
namespace {
std::mutex guard;
gmr_water_t current{};
uint64_t received;
}
void gmr_water_store(const gmr_water_t *sample,uint64_t now_ms)
{
    std::lock_guard<std::mutex> lock(guard);
    const auto revision=current.revision+1;
    current=sample?*sample:gmr_water_t{};
    current.state=sample?GMR_WATER_LIVE:GMR_WATER_INVALID;
    current.revision=revision;
    received=now_ms;
}
gmr_water_t gmr_water_read(uint64_t now_ms)
{
    std::lock_guard<std::mutex> lock(guard);
    if(current.state==GMR_WATER_LIVE && (now_ms<received || now_ms-received>=30000)){
        gmr_water_t expired{};
        expired.state=GMR_WATER_STALE;
        expired.revision=current.revision;
        return expired;
    }
    return current;
}

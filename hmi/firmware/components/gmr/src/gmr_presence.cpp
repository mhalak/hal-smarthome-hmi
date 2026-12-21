#include "gmr_presence.h"
#include <mutex>

namespace {
std::mutex guard;
gmr_presence_t current{};
bool fresh(uint64_t now)
{
    return current.known && now >= current.received_ms && now - current.received_ms < 45000;
}
}

void gmr_presence_store(bool occupied, uint64_t now)
{
    std::lock_guard<std::mutex> lock(guard);
    if (!occupied && (!fresh(now) || current.occupied)) current.vacant_since_ms = now;
    current.received_ms = now;
    current.known = true;
    current.occupied = occupied;
}

void gmr_presence_invalidate(void)
{
    std::lock_guard<std::mutex> lock(guard);
    current = {};
}

gmr_presence_t gmr_presence_read(uint64_t now)
{
    std::lock_guard<std::mutex> lock(guard);
    auto result = current;
    result.known = fresh(now);
    return result;
}

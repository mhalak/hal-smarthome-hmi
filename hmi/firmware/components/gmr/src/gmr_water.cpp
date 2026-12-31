#include "gmr_water.h"
#include <mutex>
#include <cstring>
namespace {
std::mutex guard;
gmr_water_t current{};
bool disconnected;
uint64_t received[GMR_WATER_SECTIONS]{};
unsigned sections,visible;
void copy_details(gmr_water_filter_t &to,const gmr_water_filter_t &from)
{
    const unsigned mask=GMR_FILTER_CAPACITY|GMR_FILTER_LIFETIME|GMR_FILTER_PRICE;
    to.valid=(to.valid&~mask)|(from.valid&mask);
    to.capacity_l=from.capacity_l;
    to.lifetime_days=from.lifetime_days;
    to.price_cents=from.price_cents;
    std::memcpy(to.model,from.model,sizeof to.model);
    std::memcpy(to.due_date,from.due_date,sizeof to.due_date);
}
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
    sections=visible=0;
    // A gap can start and end between two GUI ticks. A normal renewal of
    // permission for the same action must leave a continuous press intact.
    const bool continuous=sample && !disconnected && current.manual_session &&
        sample->relay==current.relay && gmr_water_control_fresh(&current,now_ms);
    current=sample?*sample:gmr_water_t{};
    current.state=sample?GMR_WATER_LIVE:GMR_WATER_INVALID;
    current.revision=revision;
    current.received_ms=now_ms;
    current.manual_session=0;
    current.fresh_sections=0;
    if(sample && manual_available(current)){
        if(!continuous && ++last_manual_session==0)++last_manual_session;
        current.manual_session=last_manual_session;
    }
    disconnected=false;
}

void gmr_water_store_section(gmr_water_section_t section,const gmr_water_t *sample,uint64_t now_ms)
{
    if(!sample || (unsigned)section>=GMR_WATER_SECTIONS)return;
    std::lock_guard<std::mutex> lock(guard);
    if(!sections || disconnected){
        const auto revision=current.revision;
        current={};
        current.revision=revision;
        sections=visible=0;
        disconnected=false;
    }
    if(section==GMR_WATER_METER){
        current.flow_lpm=sample->flow_lpm;
        current.total_m3=sample->total_m3;
        current.today_m3=sample->today_m3;
        current.month_m3=sample->month_m3;
        current.year_m3=sample->year_m3;
        current.valid=sample->valid;
        current.leak=sample->leak;
        current.group_leak=sample->group_leak;
        current.relay=sample->relay;
        current.position=sample->position;
        current.protection=sample->protection;
        current.received_ms=now_ms;
    }else if(section==GMR_WATER_FILTERS){
        for(unsigned i=0;i<3;i++){
            auto next=sample->filters[i];
            copy_details(next,current.filters[i]);
            current.filters[i]=next;
        }
    }else if(section==GMR_WATER_SOFTENER){
        const auto status=current.softener.status;
        current.softener=sample->softener;
        current.softener.status=status;
    }else if(section==GMR_WATER_DETAILS){
        for(unsigned i=0;i<3;i++)copy_details(current.filters[i],sample->filters[i]);
        current.softener.status=sample->softener.status;
    }else current.history=sample->history;
    current.state=GMR_WATER_LIVE;
    received[section]=now_ms;
    sections|=1u<<section;
    visible|=1u<<section;
    ++current.revision;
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

/* Only mask the reader's copy. Retained measurements are for display only. */
static void apply_meter_age(gmr_water_t &view,uint64_t now_ms)
{
    if(view.state!=GMR_WATER_LIVE)return;
    if(now_ms<view.received_ms || now_ms-view.received_ms>GMR_WATER_DISPLAY_MS){
        view=unavailable(GMR_WATER_STALE);
        return;
    }
    if(!disconnected && gmr_water_control_fresh(&view,now_ms))return;
    view.state=GMR_WATER_HELD;
    view.manual_session=0;
    view.relay=GMR_RELAY_UNKNOWN;
    view.position=GMR_VALVE_UNKNOWN;
    view.leak=view.group_leak=GMR_WATER_UNKNOWN;
    view.protection=GMR_PROTECTION_UNKNOWN;
    view.gateway={};
    view.softener.status=GMR_SOFT_NO_STATUS;
}

/* Readers hold guard. Expiry itself changes the revision so the GUI drops
 * expired rows even when no other packet arrives. */
static gmr_water_t read_sections(uint64_t now_ms,bool display)
{
    if(disconnected)return unavailable(GMR_WATER_INVALID);
    unsigned fresh=0;
    for(unsigned i=0;i<GMR_WATER_SECTIONS;i++)
        if((sections&(1u<<i)) && now_ms>=received[i] && now_ms-received[i]<GMR_WATER_SECTION_MS)
            fresh|=1u<<i;
    if(fresh!=visible){ visible=fresh; ++current.revision; }
    gmr_water_t result{};
    const unsigned meter=1u<<GMR_WATER_METER;
    if(display){
        /* Don't confuse an absent meter with a sample received at boot (t=0).
         * Apply the display deadline before restoring other independent groups. */
        if(sections&meter){
            result=current;
            apply_meter_age(result,now_ms);
        }else result.state=GMR_WATER_WAITING;
    }else{
        if(!fresh)return unavailable(GMR_WATER_STALE);
        if(fresh&meter)result=current;
        result.state=GMR_WATER_LIVE;
    }
    result.fresh_sections=fresh;
    result.revision=current.revision;
    const bool details=fresh&(1u<<GMR_WATER_DETAILS);
    for(unsigned i=0;i<3;i++){
        result.filters[i]=(fresh&(1u<<GMR_WATER_FILTERS))?current.filters[i]:gmr_water_filter_t{};
        if(!details)copy_details(result.filters[i],{});
        else if(!(fresh&(1u<<GMR_WATER_FILTERS)))copy_details(result.filters[i],current.filters[i]);
    }
    result.softener=(fresh&(1u<<GMR_WATER_SOFTENER))?current.softener:gmr_softener_t{};
    result.softener.status=details?current.softener.status:GMR_SOFT_NO_STATUS;
    result.history=(fresh&(1u<<GMR_WATER_HISTORY))?current.history:gmr_water_history_t{};
    return result;
}

gmr_water_t gmr_water_read(uint64_t now_ms)
{
    std::lock_guard<std::mutex> lock(guard);
    if(sections)return read_sections(now_ms,false);
    if(disconnected)return unavailable(GMR_WATER_INVALID);
    if(current.state==GMR_WATER_LIVE &&
       (now_ms<current.received_ms || now_ms-current.received_ms>=GMR_WATER_SECTION_MS))
        return unavailable(GMR_WATER_STALE);
    return current;
}

gmr_water_t gmr_water_display_read(uint64_t now_ms)
{
    std::lock_guard<std::mutex> lock(guard);
    if(sections)return read_sections(now_ms,true);
    gmr_water_t view=current;
    apply_meter_age(view,now_ms);
    return view;
}

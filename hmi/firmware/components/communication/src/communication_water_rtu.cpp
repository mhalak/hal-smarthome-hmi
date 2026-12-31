#include "communication_water_rtu.h"
#if HMI_WATER_LIVE
#include <cstring>
namespace smarthome {
namespace detail {
namespace {
uint32_t pair(const uint16_t *p)
{
    return (uint32_t(p[0])<<16)|p[1];
}
bool meter(const uint16_t *p,gmr_water_t &out)
{
    const unsigned mask=p[1];
    if(mask>0x3ff)return false;
    out.valid=mask&31;
    double *values[]={&out.flow_lpm,&out.total_m3,&out.today_m3,&out.month_m3,&out.year_m3};
    for(unsigned i=0;i<5;i++){
        if(mask&(1u<<i))*values[i]=pair(p+2+2*i)/(i?1000.0:100.0);
        if((mask&(32u<<i)) && p[12+i]>1)return false;
    }
    if(mask&32)out.leak=p[12]?GMR_WATER_WET:GMR_WATER_DRY;
    if(mask&64)out.relay=p[13]?GMR_RELAY_ON:GMR_RELAY_OFF;
    if(mask&128)out.position=p[14]?GMR_VALVE_OPEN:GMR_VALVE_CLOSED;
    if(mask&256)out.group_leak=p[15]?GMR_WATER_WET:GMR_WATER_DRY;
    if(mask&512)out.protection=p[16]?GMR_PROTECTION_ARMED:GMR_PROTECTION_DISARMED;
    return true;
}
bool filters(const uint16_t *p,gmr_water_t &out)
{
    if(p[1]>0xfff)return false;
    for(unsigned i=0;i<3;i++){
        auto &f=out.filters[i];
        const auto *v=p+2+8*i;
        const unsigned mask=(p[1]>>(4*i))&15;
        f.enabled=GMR_FILTER_VOLUME|GMR_FILTER_AGE;
        if(mask&1){ f.valid|=GMR_FILTER_LITRES; f.volume_l=pair(v); }
        if(mask&2){ f.valid|=GMR_FILTER_DAYS; f.age_days=pair(v+2); }
        if(mask&4){ f.valid|=GMR_FILTER_VOLUME; f.volume_pct=pair(v+4)/10.0; }
        if(mask&8){ f.valid|=GMR_FILTER_AGE; f.age_pct=pair(v+6)/10.0; }
    }
    return true;
}
bool unpack(const uint16_t *p,char *text,unsigned width)
{
    bool padding=false;
    for(unsigned i=0;i<width;i++){
        const uint8_t c=uint8_t(p[i/2]>>(i%2?0:8));
        if(!c)padding=true;
        else if(padding || c<32 || c>126)return false;
        text[i]=char(c);
    }
    return text[0]!=0;
}
unsigned two(const char *p){return 10*(p[0]-'0')+p[1]-'0';}
bool date(const char *p)
{
    for(unsigned i=0;i<10;i++){
        if(i==4 || i==7){ if(p[i]!='-')return false; }
        else if(p[i]<'0' || p[i]>'9')return false;
    }
    const unsigned y=two(p)*100+two(p+2),m=two(p+5),d=two(p+8);
    const bool leap=y%4==0 && (y%100!=0 || y%400==0);
    const unsigned days[]={0,31,leap?29u:28u,31,30,31,30,31,31,30,31,30,31};
    return y && m && m<=12 && d && d<=days[m];
}
bool details(const uint16_t *p,gmr_water_t &out)
{
    for(unsigned i=0;i<3;i++){
        auto &f=out.filters[i];
        const auto *v=p+2+18*i;
        const unsigned mask=p[1]>>(5*i);
        if(mask&1){
            if(!unpack(v,f.model,16) || f.model[15])return false;
            for(const char *c=f.model;*c;c++)
                if(!(*c>='A'&&*c<='Z') && !(*c>='0'&&*c<='9') && *c!='-')return false;
        }
        if((mask&2) && (!unpack(v+8,f.due_date,10) || !date(f.due_date)))return false;
        if(mask&4){
            f.capacity_l=pair(v+13);
            if(!f.capacity_l || f.capacity_l>100000000)return false;
            f.valid|=GMR_FILTER_CAPACITY;
        }
        if(mask&8){
            if(!v[15] || v[15]>36500)return false;
            f.lifetime_days=v[15];
            f.valid|=GMR_FILTER_LIFETIME;
        }
        if(mask&16){
            f.price_cents=pair(v+16);
            if(f.price_cents>10000000)return false;
            f.valid|=GMR_FILTER_PRICE;
        }
    }
    if(p[1]&0x8000){
        const gmr_soft_status_t states[]={GMR_SOFT_NO_STATUS,GMR_SOFT_ONLINE,GMR_SOFT_OFFLINE,
            GMR_SOFT_REGENERATING,GMR_SOFT_HOLIDAY,GMR_SOFT_FAULT};
        if(!p[56] || p[56]>5)return false;
        out.softener.status=states[p[56]];
    }
    return true;
}
bool history(const uint16_t *p,gmr_water_history_t &h)
{
    // Consecutive newest-first rows only. Never accept service permissions.
    const unsigned mask=p[1];
    if(mask>63 || (mask&(mask+1)))return false;
    for(unsigned i=0;mask>>i;i++){
        char *r=h.rows[i];
        if(!unpack(p+2+7*i,r,14))return false;
        if(r[0]=='S'){if(r[1]!='+')return false;}
        else if(r[0]<'1'||r[0]>'3'||(r[1]!='I'&&r[1]!='R'))return false;
        for(unsigned j=2;j<14;j++)if(r[j]<'0'||r[j]>'9')return false;
        const char day[]={r[2],r[3],r[4],r[5],'-',r[6],r[7],'-',r[8],r[9]};
        if(!date(day)||two(r+10)>23||two(r+12)>59)return false;
        if(i && std::memcmp(h.rows[i-1]+2,r+2,12)<0)return false;
        ++h.count;
    }
    h.valid=true;
    return true;
}
bool softener(const uint16_t *p,gmr_softener_t &s)
{
    const unsigned mask=p[1];
    if(mask>0x1ff)return false;
    struct Field { unsigned offset,bit,limit,scale; double *value; };
    const Field fields[]={
        {2,GMR_SOFT_SALT,1000,10,&s.salt_pct},
        {3,GMR_SOFT_AVAILABLE,100000000,10,&s.available_l},
        {5,GMR_SOFT_FLOW,10000000,100,&s.flow_lpm},
        {7,GMR_SOFT_DAYS,100000,10,&s.regen_days},
        {9,GMR_SOFT_PROGRESS,1000,10,&s.regen_pct},
        {12,GMR_SOFT_ADDED,100000000,100,&s.added_kg},
        {14,GMR_SOFT_REFILL,1000000,1,&s.refill_days}
    };
    for(unsigned i=0;i<7;i++){
        if(!(mask&(1u<<(i<5?i:i+2))))continue;
        const auto &f=fields[i];
        const auto raw=(i==0 || i==4)?p[f.offset]:pair(p+f.offset);
        if(raw>f.limit)return false;
        *f.value=double(raw)/f.scale;
        s.valid|=f.bit;
    }
    if((mask&32) && p[10]>1)return false;
    if((mask&64) && p[11]>1)return false;
    if(mask&32)s.enabled=p[10]?GMR_SOFT_ON:GMR_SOFT_OFF;
    if(mask&64)s.holiday=p[11]?GMR_SOFT_ON:GMR_SOFT_OFF;
    return true;
}
}
uint8_t WaterRtu::accept(uint64_t now,uint16_t address,const uint16_t *p,unsigned count)
{
    gmr_water_section_t group;
    if(address==3000 && count==18)group=GMR_WATER_METER;
    else if(address==3100 && count==27)group=GMR_WATER_FILTERS;
    else if(address==3200 && count==17)group=GMR_WATER_SOFTENER;
    else if(address==3300 && count==58)group=GMR_WATER_DETAILS;
    else if(address==3400 && count==45)group=GMR_WATER_HISTORY;
    else return 2;
    const auto previous=sequence[group];
    if(!p[0] || p[0]!=p[count-1] || now<received[group])return 3;
    if(previous && now-received[group]<GMR_WATER_SECTION_MS){
        const uint16_t delta=uint16_t(p[0]-previous);
        if(!delta || delta>=0x8000)return 3;
    }
    gmr_water_t sample{};
    const bool ok=group==GMR_WATER_METER?meter(p,sample):
                  group==GMR_WATER_FILTERS?filters(p,sample):
                  group==GMR_WATER_SOFTENER?softener(p,sample.softener):
                  group==GMR_WATER_DETAILS?details(p,sample):history(p,sample.history);
    if(!ok)return 3;
    gmr_water_store_section(group,&sample,now);
    sequence[group]=p[0];
    received[group]=now;
    return 0;
}
}
}
#endif

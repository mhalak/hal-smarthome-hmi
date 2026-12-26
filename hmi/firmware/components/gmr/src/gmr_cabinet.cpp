#include "gmr_cabinet.h"
#include <atomic>
#include "gmr_data.h"
#include "gmr_management.h"
#include "gmr_registry.h"
#include <cstring>
#include <mutex>
#include <new>
#include <type_traits>

namespace {
constexpr unsigned N=16, S=GMR_CABINET_SLOTS, HISTORY=12;
constexpr uint16_t UNKNOWN=UINT16_MAX;
struct Field { const char *name; uint8_t offset,width; };
constexpr Field fields[2*N]={
    {"cabinet.view.version",0,1},
    {"cabinet.view.flags",1,1},
    {"cabinet.view.session",2,2},
    {"cabinet.view.revision",4,2},
    {"cabinet.view.map_id",6,2},
    {"cabinet.view.tick_ms",8,2},
    {"cabinet.view.selected",10,1},
    {"cabinet.view.row_1",11,1},
    {"cabinet.view.row_2",12,1},
    {"cabinet.view.row_3",13,1},
    {"cabinet.view.row_4",14,1},
    {"cabinet.view.row_5",15,1},
    {"cabinet.view.row_6",16,1},
    {"cabinet.view.row_7",17,1},
    {"cabinet.view.row_8",18,1},
    {"cabinet.view.row_9",19,1},
    {"cabinet.feedback.session",20,2},
    {"cabinet.feedback.revision",22,2},
    {"cabinet.feedback.map_id",24,2},
    {"cabinet.feedback.tick_ms",26,2},
    {"cabinet.feedback.on_mask",28,1},
    {"cabinet.feedback.valid_mask",29,1},
    {"cabinet.feedback.age_0_ms",30,1},
    {"cabinet.feedback.age_1_ms",31,1},
    {"cabinet.feedback.age_2_ms",32,1},
    {"cabinet.feedback.age_3_ms",33,1},
    {"cabinet.feedback.age_4_ms",34,1},
    {"cabinet.feedback.age_5_ms",35,1},
    {"cabinet.feedback.age_6_ms",36,1},
    {"cabinet.feedback.age_7_ms",37,1},
    {"cabinet.feedback.age_8_ms",38,1},
    {"cabinet.feedback.age_9_ms",39,1}
};
std::mutex guard;
// Every batch is synchronous under guard. read_words copies values out before
// any write starts. The full view and feedback still commit in one transaction.
// Placement construction switches the active member without allocating memory.
union BatchScratch {
    struct Reads { gmr_sample_t rows[2*N]; } reads;
    struct Writes { gmr_update_t rows[2*N]; } writes;

    gmr_sample_t *begin_read() { return (::new (&reads) Reads)->rows; }
    gmr_update_t *begin_write() { return (::new (&writes) Writes)->rows; }
};
static_assert(std::is_trivial<BatchScratch>::value, "Batch storage requires trivial lifetimes");
BatchScratch batches;
gmr_handle_t handles[2*N];
gmr_t *owner;
uint64_t origin;
uint32_t ticks[HISTORY],count,head,filter;
bool accepted,visible=true;
uint64_t last_write;
uint32_t accepted_tick;

uint32_t get32(const uint16_t *p){return (uint32_t(p[0])<<16)|p[1];}
void put32(uint16_t *p,uint32_t value){p[0]=uint16_t(value>>16);p[1]=uint16_t(value);}
uint32_t advance(uint32_t n){return n==UINT32_MAX?1:n+1;}

void stage(gmr_update_t *updates,unsigned first,const uint16_t *words,uint64_t now)
{
    for(unsigned i=first;i<first+N;++i){
        auto &u=updates[i];
        u={};
        u.handle=handles[i];
        u.sample.type=GMR_U32;
        u.sample.quality=words?GMR_VALID:GMR_MISSING;
        u.sample.received_ms=now;
        if(!words)continue;
        const auto *p=words+(fields[i].offset%GMR_CABINET_WORDS);
        u.sample.value.u32=fields[i].width==2?get32(p):*p;
    }
}
bool read_words(uint16_t *words,unsigned elements,uint64_t now)
{
    auto *samples=batches.begin_read();
    if(!owner || gmr_read_batch(owner,GMR_SYSTEM,handles,elements,now,samples,nullptr)!=GMR_OK)return false;
    for(unsigned i=0;i<elements;++i){
        const auto &s=samples[i];
        if(s.quality!=GMR_VALID)return false;
        uint16_t *p=words+fields[i].offset;
        if(fields[i].width==2)put32(p,s.value.u32);
        else *p=uint16_t(s.value.u32);
    }
    return true;
}
std::atomic_bool active{false};
bool commit(const uint16_t *v,bool changed,uint64_t now)
{
    auto *updates=batches.begin_write();
    stage(updates,0,v,now);
    if(changed)stage(updates,N,nullptr,now);
    if(gmr_write_batch(owner,GMR_SYSTEM,updates,changed?2*N:N)!=GMR_OK)return false;
    if(now>last_write)last_write=now;
    active.store((v[1]&GMR_CABINET_ACTIVE)!=0);
    if(changed){count=head=0;accepted=false;}
    if(v[1]&GMR_CABINET_ACTIVE){
        ticks[head]=get32(v+8);
        head=(head+1)%HISTORY;
        if(count<HISTORY)++count;
    }
    return true;
}
bool same_bit(uint16_t mask,unsigned i,unsigned j){return ((mask>>i)&1)==((mask>>j)&1);}
bool coherent(const uint16_t *v,const uint16_t *f)
{
    const unsigned on=f[8],valid=f[9];
    if((on&~valid)||(valid>>S))return false;
    for(unsigned i=0;i<S;++i){
        const uint16_t id=v[10+i],age=f[10+i];
        if((valid>>i)&1u){
            if(!id||age>=GMR_CABINET_EXPIRY_MS)return false;
        }else if(age!=UNKNOWN)return false;
        for(unsigned j=0;j<i;++j){
            if(id==v[10+j]&&(!same_bit(valid,i,j)||!same_bit(on,i,j)||age!=f[10+j]))return false;
        }
    }
    return true;
}
}

bool gmr_cabinet_start(gmr_t *r,uint32_t session,uint64_t now)
{
    std::lock_guard<std::mutex> lock(guard);
    if(owner||!r||!session)return false;
    gmr_versions_t v{};
    if(gmr_versions(r,&v)!=GMR_OK||v.capacity-v.count<2*N)return false;
    for(const auto &f:fields){
        gmr_handle_t h;
        if(gmr_find(r,GMR_SYSTEM,f.name,&h)!=GMR_NOT_FOUND)return false;
        for(unsigned w=0;w<f.width;++w){
            uint16_t off;
            if(gmr_find_by_modbus(r,GMR_SYSTEM,GMR_ACCESS_READ,GMR_CABINET_VIEW+f.offset+w,
                                  &h,&off,nullptr,nullptr)!=GMR_NOT_FOUND)return false;
        }
    }
    for(unsigned i=0;i<2*N;++i){
        const auto &f=fields[i];
        gmr_descriptor_t d{};
        std::strcpy(d.group,"cabinet");std::strcpy(d.owner,"cabinet");
        std::strcpy(d.name,f.name);std::strcpy(d.display_name,f.name);
        if(std::strstr(f.name,"_ms"))std::strcpy(d.unit,"ms");
        d.type=GMR_U32;
        // Generic Modbus, MQTT and logical transport writes cannot bypass frame validation.
        d.read_mask=GMR_LOCAL|GMR_SYSTEM;d.write_mask=GMR_SYSTEM;
        d.modbus_mapped=true;d.modbus_address=GMR_CABINET_VIEW+f.offset;
        d.modbus_words=f.width;d.wire_type=f.width==1?GMR_WIRE_U16:GMR_WIRE_U32;
        d.max_age_ms=i<N?0:GMR_CABINET_EXPIRY_MS;
        if(gmr_register(r,&d,&handles[i])!=GMR_OK)return false;
    }
    owner=r;origin=now;filter=0;
    uint16_t words[20]={1};
    put32(words+2,session);put32(words+4,1);
    if(commit(words,true,now))return true;
    owner=nullptr;
    return false;
}

bool gmr_cabinet_active(void){return active.load();}

bool gmr_cabinet_bound(gmr_t *r)
{
    std::lock_guard<std::mutex> lock(guard);
    return r&&r==owner;
}

static bool publish_locked(const gmr_cabinet_view_t *v,uint64_t now)
{
    if(!v || (v->flags&~7u) || (v->flags&&!(v->flags&GMR_CABINET_ACTIVE)) ||
       ((v->flags&GMR_CABINET_POPUP)&&!v->ids[0]))return false;
    if(!v->flags)for(auto id:v->ids)if(id)return false;
    uint16_t buf[20];
    if(!read_words(buf,N,now)||now<origin||now-origin<get32(buf+8))return false;
    bool reset=now-origin>=UINT32_MAX || (get32(buf+6)!=v->map_id && get32(buf+6)!=0);
    const bool changed=buf[1]!=v->flags||filter!=v->filter_revision||
        get32(buf+6)!=v->map_id||std::memcmp(buf+10,v->ids,sizeof v->ids);
    if(!changed&&!reset&&(!v->flags||now-origin-get32(buf+8)<500))return true;
    reset=reset||(changed&&get32(buf+4)==UINT32_MAX);
    if(reset)put32(buf+2,advance(get32(buf+2)));
    if(changed||reset)put32(buf+4,reset?1:advance(get32(buf+4)));
    buf[1]=v->flags;
    put32(buf+6,v->map_id);put32(buf+8,reset?0:uint32_t(now-origin));
    std::memcpy(buf+10,v->ids,sizeof v->ids);
    if(!commit(buf,changed||reset,now))return false;
    if(reset)origin=now;
    filter=v->filter_revision;
    return true;
}

bool gmr_cabinet_publish(const gmr_cabinet_view_t *v,uint64_t now)
{
    std::lock_guard<std::mutex> lock(guard);
    if(!visible)return owner!=nullptr;
    return publish_locked(v,now);
}

void gmr_cabinet_display(bool lit,uint64_t now)
{
    std::lock_guard<std::mutex> lock(guard);
    visible=lit;
    if(!owner||lit)return;
    uint16_t words[20];
    if(!read_words(words,N,now))return;
    gmr_cabinet_view_t idle{};
    idle.map_id=get32(words+6);
    (void)publish_locked(&idle,now<last_write?last_write:now);
}

bool gmr_cabinet_view(gmr_t *r,uint16_t *words)
{
    std::lock_guard<std::mutex> lock(guard);
    return r&&r==owner&&words&&read_words(words,N,0);
}

bool gmr_cabinet_feedback(gmr_t *r,const uint16_t *w,uint64_t now)
{
    std::lock_guard<std::mutex> lock(guard);
    uint16_t v[20];
    if(!visible||!r||r!=owner||!w||!read_words(v,N,now)||!(v[1]&GMR_CABINET_ACTIVE)||
       std::memcmp(v+2,w,6*sizeof(uint16_t))||!coherent(v,w))return false;
    const uint32_t tick=get32(w+6);
    if(now<origin||now-origin<tick||now-origin-tick>=GMR_CABINET_EXPIRY_MS||
       (accepted&&tick<=accepted_tick))return false;
    unsigned i=0;
    while(i<count&&ticks[i]!=tick)++i;
    if(i==count)return false;
    auto *updates=batches.begin_write();
    stage(updates,N,w,now);
    if(gmr_write_batch(owner,GMR_SYSTEM,updates+N,N)!=GMR_OK)return false;
    if(now>last_write)last_write=now;
    accepted=true;accepted_tick=tick;
    return true;
}

bool gmr_cabinet_sample(uint64_t now,gmr_cabinet_output_t *out)
{
    if(!out)return false;
    *out={};
    for(auto &age:out->age_ms)age=UNKNOWN;
    std::lock_guard<std::mutex> lock(guard);
    uint16_t words[40]{};
    if(!owner||now<origin)return false;
    const bool ready=read_words(words,2*N,now);
    if(!words[0])return false;
    std::memcpy(out->ids,words+10,sizeof out->ids);
    out->flags=words[1];
    out->session=get32(words+2);
    out->revision=get32(words+4);
    out->map_id=get32(words+6);
    if(!visible||!ready||!accepted||now-origin<accepted_tick)return true;
    const uint64_t delta=now-origin-accepted_tick;
    if(delta>=GMR_CABINET_EXPIRY_MS)return true;
    for(unsigned i=0;i<S;++i){
        const unsigned bit=1u<<i;
        const uint64_t age=words[30+i]+delta;
        if((words[29]&bit)&&age<GMR_CABINET_EXPIRY_MS){
            out->age_ms[i]=uint16_t(age);
            out->valid|=bit;
            out->on|=words[28]&bit;
        }
    }
    return true;
}

void gmr_cabinet_disconnect(gmr_t *r,uint64_t now)
{
    std::lock_guard<std::mutex> lock(guard);
    uint16_t v[20];
    if(!r||r!=owner||!read_words(v,N,now))return;
    // Transport and GUI sample the same clock before acquiring this lock.
    // A racing GUI publication must not make loss invalidation go backwards.
    if(now<last_write)now=last_write;
    put32(v+2,advance(get32(v+2)));put32(v+4,1);put32(v+8,0);
    if(commit(v,true,now))origin=now;
}

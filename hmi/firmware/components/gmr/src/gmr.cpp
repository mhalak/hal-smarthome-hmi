#include "gmr.h"
#include <cmath>
#include <cstring>
#include <mutex>
#include <new>

namespace {
constexpr uint32_t all_actors=GMR_LOCAL|GMR_TRANSPORT|GMR_SIMULATOR|GMR_SYSTEM;
struct Entry {
    bool used;
    bool dynamic_identity; // retained even when inactive (tombstone)
    gmr_descriptor_t descriptor;
    gmr_sample_t sample;
    uint64_t changed;
};
bool actor_valid(gmr_actor_t actor)
{
    return actor==GMR_LOCAL||actor==GMR_TRANSPORT||actor==GMR_SIMULATOR||actor==GMR_SYSTEM;
}
bool permitted(uint32_t mask,gmr_actor_t actor)
{
    return (mask&static_cast<uint32_t>(actor))!=0;
}
bool terminated(const char *s,size_t cap)
{
    if(!s)return false;
    for(size_t i=0;i<cap;i++)if(!s[i])return true;
    return false;
}
bool canonical_name(const char *s)
{
    if(!s[0]||s[0]=='.')return false;
    char previous=0;
    for(;*s;s++){
        const char c=*s;
        if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_'||c=='-'||c=='.'))return false;
        if(c=='.'&&previous=='.')return false;
        if(c=='_'&&(previous==0||previous=='.'))return false;
        previous=c;
    }
    return previous!='.';
}
bool topic_valid(const char *s)
{
    for(;*s;s++){
        const auto c=static_cast<unsigned char>(*s);
        if(c<0x21||c>0x7e||c=='#'||c=='+')return false;
    }
    return true;
}
unsigned physical_words(gmr_type_t t)
{
    switch(t){
    case GMR_BOOL:return 1;
    case GMR_I32:case GMR_U32:case GMR_F32:return 2;
    case GMR_F64:return 4;
    default:return 0; // Text encoding belongs to the directory contract (#53).
    }
}
unsigned wire_words(gmr_wire_t w)
{
    switch(w){
    case GMR_WIRE_S16:case GMR_WIRE_U16:return 1;
    case GMR_WIRE_S32:case GMR_WIRE_U32:return 2;
    default:return 0;
    }
}
constexpr uint8_t max_decimals=6;
/* Wire metadata: unmapped entities carry none; a wire type needs a numeric canonical type and
 * fixes the width; scaling needs a floating canonical type (an integer is never scaled lossily);
 * word order only exists for two words. */
bool wire_valid(const gmr_descriptor_t &d)
{
    const int wire=static_cast<int>(d.wire_type),order=static_cast<int>(d.word_order);
    if(wire<GMR_WIRE_NATIVE||wire>GMR_WIRE_U32||order<GMR_WORDS_HIGH_FIRST||order>GMR_WORDS_LOW_FIRST||
       d.decimals>max_decimals)return false;
    if(!d.modbus_mapped)return wire==GMR_WIRE_NATIVE&&order==GMR_WORDS_HIGH_FIRST&&!d.decimals;
    unsigned words=physical_words(d.type);
    if(d.wire_type!=GMR_WIRE_NATIVE){
        if(d.type!=GMR_I32&&d.type!=GMR_U32&&d.type!=GMR_F32&&d.type!=GMR_F64)return false;
        words=wire_words(d.wire_type);
        if(d.decimals&&d.type!=GMR_F32&&d.type!=GMR_F64)return false;
    }else if(d.decimals)return false;
    if(!words||d.modbus_words!=words)return false;
    return words==2||d.word_order==GMR_WORDS_HIGH_FIRST;
}
bool descriptor_valid(const gmr_descriptor_t &d)
{
    if(!terminated(d.name,sizeof d.name)||!canonical_name(d.name)||
       !terminated(d.display_name,sizeof d.display_name)||
       !terminated(d.group,sizeof d.group)||!canonical_name(d.group)||
       !terminated(d.owner,sizeof d.owner)||!canonical_name(d.owner)||
       !terminated(d.unit,sizeof d.unit)||!terminated(d.mqtt_topic,sizeof d.mqtt_topic)||
       !topic_valid(d.mqtt_topic))return false;
    if(d.type<GMR_BOOL||d.type>GMR_TEXT||((d.read_mask|d.write_mask)&~all_actors)||
       !(d.read_mask|d.write_mask))return false;
    if(d.range_enabled&&(d.type==GMR_BOOL||d.type==GMR_TEXT||
       !std::isfinite(d.min)||!std::isfinite(d.max)||d.min>d.max))return false;
    if(!wire_valid(d))return false;
    if(d.modbus_mapped){
        if(static_cast<uint32_t>(d.modbus_address)+d.modbus_words>65536u)return false;
    }else if(d.modbus_words||d.modbus_address)return false;
    return true;
}
template<size_t N> void clean_tail(char (&s)[N])
{
    const size_t n=std::strlen(s);
    std::memset(s+n,0,N-n);
}
gmr_descriptor_t owned_descriptor(const gmr_descriptor_t &d,gmr_handle_t h)
{
    auto out=d;
    out.handle=h;
    clean_tail(out.name);clean_tail(out.display_name);clean_tail(out.group);
    clean_tail(out.owner);clean_tail(out.unit);clean_tail(out.mqtt_topic);
    if(!out.range_enabled){out.min=0;out.max=0;}
    return out;
}
bool compatible(const gmr_descriptor_t &a,const gmr_descriptor_t &b)
{
    return (!b.handle||a.handle==b.handle)&&a.type==b.type&&
        !std::strcmp(a.name,b.name)&&!std::strcmp(a.display_name,b.display_name)&&
        !std::strcmp(a.group,b.group)&&!std::strcmp(a.owner,b.owner)&&
        !std::strcmp(a.unit,b.unit)&&!std::strcmp(a.mqtt_topic,b.mqtt_topic)&&
        a.read_mask==b.read_mask&&a.write_mask==b.write_mask&&a.max_age_ms==b.max_age_ms&&
        a.range_enabled==b.range_enabled&&(!a.range_enabled||(a.min==b.min&&a.max==b.max))&&
        a.modbus_mapped==b.modbus_mapped&&a.modbus_address==b.modbus_address&&a.modbus_words==b.modbus_words&&
        a.wire_type==b.wire_type&&a.word_order==b.word_order&&a.decimals==b.decimals;
}
bool overlaps(const gmr_descriptor_t &a,const gmr_descriptor_t &b)
{
    return a.modbus_mapped&&b.modbus_mapped&&
        static_cast<uint32_t>(a.modbus_address)<static_cast<uint32_t>(b.modbus_address)+b.modbus_words&&
        static_cast<uint32_t>(b.modbus_address)<static_cast<uint32_t>(a.modbus_address)+a.modbus_words;
}
bool range_valid(const gmr_dynamic_range_t &c,size_t capacity)
{
    return c.first_handle&&c.first_handle<=capacity&&c.slots&&
        c.slots<=capacity-c.first_handle+1&&c.stride_words&&
        static_cast<uint64_t>(c.base_address)+static_cast<uint64_t>(c.slots)*c.stride_words<=65536;
}
bool same_range(const gmr_dynamic_range_t &a,const gmr_dynamic_range_t &b)
{
    return a.first_handle==b.first_handle&&a.slots==b.slots&&
        a.base_address==b.base_address&&a.stride_words==b.stride_words;
}
bool in_range(const gmr_dynamic_range_t &c,gmr_handle_t h)
{
    return h>=c.first_handle&&h-c.first_handle<c.slots;
}
bool intersects_range(const gmr_dynamic_range_t &c,const gmr_descriptor_t &d)
{
    return d.modbus_mapped&&
        static_cast<uint64_t>(d.modbus_address)<static_cast<uint64_t>(c.base_address)+uint64_t(c.slots)*c.stride_words&&
        static_cast<uint32_t>(d.modbus_address)+d.modbus_words>c.base_address;
}
bool dynamic_compatible(const gmr_descriptor_t &a,const gmr_descriptor_t &b)
{
    auto candidate=b;
    std::strcpy(candidate.display_name,a.display_name);
    return compatible(a,candidate);
}
bool identity_conflict(const gmr_descriptor_t &a,const gmr_descriptor_t &b)
{
    return !std::strcmp(a.name,b.name)||
        (a.mqtt_topic[0]&&b.mqtt_topic[0]&&!std::strcmp(a.mqtt_topic,b.mqtt_topic))||
        overlaps(a,b);
}
unsigned char fold(unsigned char c)
{
    return c>='A'&&c<='Z'?static_cast<unsigned char>(c-'A'+'a'):c;
}
bool matches(const char *text,const char *q,gmr_match_t mode)
{
    if(!*q)return mode!=GMR_EXACT||!*text;
    for(const char *p=text;*p;p++){
        const char *a=p,*b=q;
        while(*a&&*b&&fold(static_cast<unsigned char>(*a))==fold(static_cast<unsigned char>(*b))){a++;b++;}
        if(!*b&&(mode!=GMR_EXACT||!*a))return true;
        if(mode!=GMR_SUBSTRING)break;
    }
    return false;
}
gmr_result_t normalize(const Entry &e,const gmr_sample_t &s,gmr_sample_t &out)
{
    if(s.type!=e.descriptor.type)return GMR_TYPE_MISMATCH;
    if(s.quality<GMR_MISSING||s.quality>GMR_INVALID||
       (s.sample_utc_known&&s.sample_utc_ms<=0))return GMR_INVALID_VALUE;
    if(s.received_ms<e.sample.received_ms)return GMR_OUT_OF_ORDER;
    out={};
    out.type=s.type;out.quality=s.quality;out.received_ms=s.received_ms;
    out.sample_utc_known=s.sample_utc_known;
    out.sample_utc_ms=s.sample_utc_known?s.sample_utc_ms:0;
    if(s.quality!=GMR_VALID)return GMR_OK;
    double numeric=0;
    switch(s.type){
    case GMR_BOOL:
        if(s.value.boolean>1)return GMR_INVALID_VALUE;
        out.value.boolean=s.value.boolean;break;
    case GMR_I32:out.value.i32=s.value.i32;numeric=s.value.i32;break;
    case GMR_U32:out.value.u32=s.value.u32;numeric=s.value.u32;break;
    case GMR_F32:out.value.f32=s.value.f32;numeric=s.value.f32;break;
    case GMR_F64:out.value.f64=s.value.f64;numeric=s.value.f64;break;
    case GMR_TEXT:
        if(!terminated(s.value.text,sizeof s.value.text))return GMR_INVALID_VALUE;
        std::strcpy(out.value.text,s.value.text);break;
    default:return GMR_TYPE_MISMATCH;
    }
    if(!std::isfinite(numeric)||(e.descriptor.range_enabled&&
       (numeric<e.descriptor.min||numeric>e.descriptor.max)))return GMR_INVALID_VALUE;
    return GMR_OK;
}
bool equal_sample(const gmr_sample_t &a,const gmr_sample_t &b)
{
    if(a.type!=b.type||a.quality!=b.quality||a.received_ms!=b.received_ms||
       a.sample_utc_known!=b.sample_utc_known||a.sample_utc_ms!=b.sample_utc_ms)return false;
    if(a.quality!=GMR_VALID)return true;
    switch(a.type){
    case GMR_BOOL:return a.value.boolean==b.value.boolean;
    case GMR_I32:return a.value.i32==b.value.i32;
    case GMR_U32:return a.value.u32==b.value.u32;
    case GMR_F32:return a.value.f32==b.value.f32;
    case GMR_F64:return a.value.f64==b.value.f64;
    case GMR_TEXT:return !std::strcmp(a.value.text,b.value.text);
    default:return false;
    }
}
bool expired(const Entry &e,uint64_t now)
{
    // A caller can capture now before a concurrent writer acquires the lock.
    // In that case the new sample has age zero, not an expired/underflowed age.
    return e.sample.quality==GMR_VALID&&e.descriptor.max_age_ms&&
        now>=e.sample.received_ms&&now-e.sample.received_ms>e.descriptor.max_age_ms;
}
gmr_sample_t effective(const Entry &e,uint64_t now)
{
    auto s=e.sample;
    if(expired(e,now)){s.quality=GMR_STALE;s.value={};}
    return s;
}
}

struct gmr_registry {
    std::mutex mutex;
    Entry *entries=nullptr;
    size_t capacity=0,count=0;
    uint64_t revision=0,generation=0;
    bool dynamic_configured=false;
    gmr_dynamic_range_t dynamic_range{};
    gmr_structural_token_t pending_token=0,next_token=0;
    gmr_dynamic_range_t pending_range{};
    gmr_descriptor_t *pending_items=nullptr;
    size_t pending_count=0,pending_active_count=0;
    ~gmr_registry(){delete[] pending_items;delete[] entries;}
    Entry *find(gmr_handle_t h){
        return h&&h<=capacity&&entries[h-1].used?&entries[h-1]:nullptr;
    }
    gmr_versions_t versions() const {return {revision,generation,count,capacity};}
};

namespace {
gmr_result_t get_read(gmr_t *r,gmr_actor_t actor,gmr_handle_t h,Entry **out)
{
    Entry *e=r->find(h);
    if(!e)return GMR_NOT_FOUND;
    if(!permitted(e->descriptor.read_mask,actor))return GMR_DENIED;
    *out=e;
    return GMR_OK;
}
}

extern "C" {

size_t gmr_storage_bytes(size_t capacity)
{
    return capacity&&capacity<=GMR_MAX_CAPACITY?sizeof(gmr_t)+capacity*sizeof(Entry):0;
}
gmr_t *gmr_create(size_t capacity)
{
    if(!gmr_storage_bytes(capacity))return nullptr;
    auto *r=new(std::nothrow) gmr_t;
    if(!r)return nullptr;
    r->entries=new(std::nothrow) Entry[capacity]{};
    if(!r->entries){delete r;return nullptr;}
    r->capacity=capacity;
    return r;
}
void gmr_destroy(gmr_t *r){delete r;}
gmr_t *gmr_global(void)
{
    static gmr_t *const instance=gmr_create(GMR_DEFAULT_CAPACITY);
    return instance;
}

gmr_result_t gmr_register(gmr_t *r,const gmr_descriptor_t *d,gmr_handle_t *out)
{
    if(!r||!d||!out||!descriptor_valid(*d))return GMR_BAD_ARGUMENT;
    std::lock_guard<std::mutex> lock(r->mutex);
    if(r->pending_token)return GMR_CONFLICT;
    if(d->handle>r->capacity)return GMR_CAPACITY;
    if(r->dynamic_configured&&
       (in_range(r->dynamic_range,d->handle)||intersects_range(r->dynamic_range,*d)))return GMR_CONFLICT;
    for(size_t i=0;i<r->capacity;i++){
        const auto &e=r->entries[i];
        if(e.dynamic_identity){
            if(identity_conflict(e.descriptor,*d))return GMR_CONFLICT;
            continue;
        }
        if(!e.used)continue;
        if(!std::strcmp(e.descriptor.name,d->name)){
            if(!compatible(e.descriptor,*d))return GMR_CONFLICT;
            *out=e.descriptor.handle;
            return GMR_OK;
        }
        if((d->mqtt_topic[0]&&!std::strcmp(e.descriptor.mqtt_topic,d->mqtt_topic))||
           overlaps(e.descriptor,*d))return GMR_CONFLICT;
    }
    size_t index=0;
    if(d->handle){
        index=d->handle-1;
        if(r->entries[index].used)return GMR_CONFLICT;
    }else{
        while(index<r->capacity&&(r->entries[index].used||
              (r->dynamic_configured&&in_range(r->dynamic_range,static_cast<gmr_handle_t>(index+1)))))index++;
        if(index==r->capacity)return GMR_CAPACITY;
    }
    auto &e=r->entries[index];
    e={};e.used=true;e.descriptor=owned_descriptor(*d,static_cast<gmr_handle_t>(index+1));
    e.sample.type=d->type;e.sample.quality=GMR_MISSING;
    r->count++;r->revision++;
    *out=e.descriptor.handle;
    return GMR_OK;
}
static gmr_result_t validate_dynamic_locked(gmr_t *r,const gmr_dynamic_range_t *range,
                                 uint64_t expected_revision,const gmr_descriptor_t *items,size_t count)
{
    if(expected_revision!=r->revision)return GMR_CONFLICT;
    if(r->dynamic_configured&&!same_range(r->dynamic_range,*range))return GMR_CONFLICT;

    // Preflight the complete reservation, even unallocated slots/words.
    // Static registrations remain legal only outside the reserved interval.
    for(size_t i=0;i<r->capacity;i++){
        const auto &e=r->entries[i];
        if(e.used&&!e.dynamic_identity&&
           (in_range(*range,static_cast<gmr_handle_t>(i+1))||
            intersects_range(*range,e.descriptor)))return GMR_CONFLICT;
    }
    for(size_t i=0;i<count;i++){
        const auto &d=items[i];
        if(!descriptor_valid(d)||!in_range(*range,d.handle))return GMR_BAD_ARGUMENT;
        if(d.modbus_mapped){
            const auto address=uint64_t(range->base_address)+
                uint64_t(d.handle-range->first_handle)*range->stride_words;
            if(d.modbus_address!=address||d.modbus_words>range->stride_words)
                return GMR_BAD_ARGUMENT;
        }
        const auto &slot=r->entries[d.handle-1];
        // Tombstones protect old handles and identity semantics within this boot.
        if(slot.dynamic_identity&&!dynamic_compatible(slot.descriptor,d))return GMR_CONFLICT;
        for(size_t j=0;j<i;j++)
            if(d.handle==items[j].handle||identity_conflict(d,items[j]))return GMR_CONFLICT;
        for(size_t j=0;j<r->capacity;j++){
            const auto &old=r->entries[j];
            if(j==d.handle-1||(!old.used&&!old.dynamic_identity))continue;
            if(identity_conflict(d,old.descriptor))return GMR_CONFLICT;
        }
    }

    return GMR_OK;
}
gmr_result_t gmr_validate_dynamic(gmr_t *r,const gmr_dynamic_range_t *range,
                                 uint64_t expected_revision,const gmr_descriptor_t *items,size_t count)
{
    if(!r||!range||(count&&!items)||!range_valid(*range,r->capacity))return GMR_BAD_ARGUMENT;
    if(count>range->slots)return GMR_CAPACITY;
    std::lock_guard<std::mutex> lock(r->mutex);
    return validate_dynamic_locked(r,range,expected_revision,items,count);
}
static void apply_dynamic_locked(gmr_t *r,const gmr_dynamic_range_t *range,
    const gmr_descriptor_t *items,size_t count,bool force_revision)
{
    // Nothing below can fail or allocate. Readers/writers serialize on this
    // same lock, so retained entries keep the latest concurrent sample.
    bool changed=!r->dynamic_configured;
    r->dynamic_configured=true;
    r->dynamic_range=*range;
    for(size_t i=0;i<range->slots;i++){
        const auto h=range->first_handle+static_cast<gmr_handle_t>(i);
        auto &e=r->entries[h-1];
        const gmr_descriptor_t *candidate=nullptr;
        for(size_t j=0;j<count;j++)if(items[j].handle==h){candidate=&items[j];break;}
        if(!candidate){
            if(e.used){
                e.used=false;
                e.sample={};e.changed=0;
                r->count--;changed=true;
            }
            continue;
        }
        if(!e.used){
            e={};e.used=true;e.dynamic_identity=true;
            e.descriptor=owned_descriptor(*candidate,h);
            e.sample.type=candidate->type;e.sample.quality=GMR_MISSING;
            r->count++;changed=true;
        }else if(std::strcmp(e.descriptor.display_name,candidate->display_name)){
            std::strcpy(e.descriptor.display_name,candidate->display_name);
            clean_tail(e.descriptor.display_name);
            changed=true;
        }
    }
    if(changed||force_revision)r->revision++;
}
gmr_result_t gmr_replace_dynamic(gmr_t *r,const gmr_dynamic_range_t *range,
                                 uint64_t expected_revision,const gmr_descriptor_t *items,
                                 size_t count,uint64_t *out_revision)
{
    if(!r||!range||!out_revision||(count&&!items)||!range_valid(*range,r->capacity))
        return GMR_BAD_ARGUMENT;
    if(count>range->slots)return GMR_CAPACITY;
    std::lock_guard<std::mutex> lock(r->mutex);
    if(r->pending_token)return GMR_CONFLICT;
    const auto checked=validate_dynamic_locked(r,range,expected_revision,items,count);
    if(checked!=GMR_OK)return checked;
    apply_dynamic_locked(r,range,items,count,false);
    *out_revision=r->revision;
    return GMR_OK;
}
static gmr_result_t prepare_dynamic(gmr_t *r,const gmr_dynamic_range_t *range,
    uint64_t expected_revision,const gmr_descriptor_t *items,size_t active_count,
    size_t count,bool full_history,gmr_structural_token_t *token)
{
    if(!r||!range||!token||active_count>count||(count&&!items)||!range_valid(*range,r->capacity))
        return GMR_BAD_ARGUMENT;
    if(count>range->slots)return GMR_CAPACITY;
    // Allocate and copy outside the data mutex. Caller owns stable input for
    // this call; subsequent changes cannot affect the reserved candidate.
    auto *copy=count?new(std::nothrow) gmr_descriptor_t[count]:nullptr;
    if(count&&!copy)return GMR_CAPACITY;
    for(size_t i=0;i<count;i++)copy[i]=items[i];
    gmr_result_t result=GMR_CONFLICT;
    {
        std::lock_guard<std::mutex> lock(r->mutex);
        if(!r->pending_token){
            result=validate_dynamic_locked(r,range,expected_revision,copy,count);
            if(result==GMR_OK&&full_history){
                for(size_t i=0;i<r->capacity;i++){
                    if(!r->entries[i].dynamic_identity)continue;
                    bool found=false;
                    for(size_t j=0;j<count;j++){
                        if(copy[j].handle==i+1){found=true;break;}
                    }
                    if(!found){result=GMR_CONFLICT;break;}
                }
            }
            if(result==GMR_OK){
                // Do not wrap tokens or structural revisions into an old fence.
                if(r->next_token==UINT64_MAX||r->revision==UINT64_MAX)result=GMR_CAPACITY;
                else{
                    r->pending_range=*range;r->pending_items=copy;r->pending_count=count;
                    r->pending_active_count=active_count;
                    r->pending_token=++r->next_token;
                    *token=r->pending_token;
                    copy=nullptr;
                }
            }
        }
    }
    delete[] copy;
    return result;
}
gmr_result_t gmr_prepare_dynamic(gmr_t *r,const gmr_dynamic_range_t *range,
    uint64_t expected_revision,const gmr_descriptor_t *items,size_t count,
    gmr_structural_token_t *token)
{
    return prepare_dynamic(r,range,expected_revision,items,count,count,false,token);
}
gmr_result_t gmr_prepare_dynamic_history(gmr_t *r,const gmr_dynamic_range_t *range,
    uint64_t expected_revision,const gmr_descriptor_t *items,size_t active_count,
    size_t total_count,gmr_structural_token_t *token)
{
    return prepare_dynamic(r,range,expected_revision,items,active_count,total_count,true,token);
}
gmr_result_t gmr_commit_dynamic(gmr_t *r,gmr_structural_token_t token,uint64_t *out_revision)
{
    if(!r||!token||!out_revision)return GMR_BAD_ARGUMENT;
    gmr_descriptor_t *released=nullptr;
    {
        std::lock_guard<std::mutex> lock(r->mutex);
        if(r->pending_token!=token)return GMR_CONFLICT;
        apply_dynamic_locked(r,&r->pending_range,r->pending_items,r->pending_active_count,true);
        // Full-history preparation validated these identities together with
        // active members. Newly restored inactive entries have no live sample.
        for(size_t i=r->pending_active_count;i<r->pending_count;i++){
            const auto &d=r->pending_items[i];
            auto &e=r->entries[d.handle-1];
            if(!e.dynamic_identity){
                e={};e.dynamic_identity=true;
                e.descriptor=owned_descriptor(d,d.handle);
            }
        }
        *out_revision=r->revision;
        released=r->pending_items;
        r->pending_items=nullptr;r->pending_count=0;r->pending_active_count=0;r->pending_token=0;
    }
    delete[] released;
    return GMR_OK;
}
gmr_result_t gmr_abort_dynamic(gmr_t *r,gmr_structural_token_t token)
{
    if(!r||!token)return GMR_BAD_ARGUMENT;
    gmr_descriptor_t *released=nullptr;
    {
        std::lock_guard<std::mutex> lock(r->mutex);
        if(r->pending_token!=token)return GMR_CONFLICT;
        released=r->pending_items;
        r->pending_items=nullptr;r->pending_count=0;r->pending_active_count=0;r->pending_token=0;
    }
    delete[] released;
    return GMR_OK;
}
gmr_result_t gmr_versions(gmr_t *r,gmr_versions_t *out)
{
    if(!r||!out)return GMR_BAD_ARGUMENT;
    std::lock_guard<std::mutex> lock(r->mutex);
    *out=r->versions();
    return GMR_OK;
}
gmr_result_t gmr_find(gmr_t *r,gmr_actor_t actor,const char *name,gmr_handle_t *out)
{
    if(!r||!out||!actor_valid(actor)||!terminated(name,GMR_NAME_CAP)||!*name)return GMR_BAD_ARGUMENT;
    std::lock_guard<std::mutex> lock(r->mutex);
    for(size_t i=0;i<r->capacity;i++){
        const auto &e=r->entries[i];
        if(!e.used||std::strcmp(e.descriptor.name,name))continue;
        if(!permitted(e.descriptor.read_mask,actor))return GMR_DENIED;
        *out=e.descriptor.handle;
        return GMR_OK;
    }
    return GMR_NOT_FOUND;
}
gmr_result_t gmr_describe(gmr_t *r,gmr_actor_t actor,gmr_handle_t h,gmr_descriptor_t *out)
{
    if(!r||!out||!actor_valid(actor))return GMR_BAD_ARGUMENT;
    std::lock_guard<std::mutex> lock(r->mutex);
    Entry *e=nullptr;
    const auto result=get_read(r,actor,h,&e);
    if(result==GMR_OK)*out=e->descriptor;
    return result;
}
gmr_result_t gmr_find_by_modbus(gmr_t *r,gmr_actor_t actor,gmr_access_t access,uint16_t address,
                                gmr_handle_t *out,uint16_t *word_offset,uint64_t *revision,
                                gmr_descriptor_t *descriptor)
{
    if(!r||!out||!word_offset||!actor_valid(actor)||(access!=GMR_ACCESS_READ&&access!=GMR_ACCESS_WRITE))
        return GMR_BAD_ARGUMENT;
    std::lock_guard<std::mutex> lock(r->mutex);
    for(size_t i=0;i<r->capacity;i++){
        const auto &e=r->entries[i];
        if(!e.used||!e.descriptor.modbus_mapped)continue;
        const uint32_t first=e.descriptor.modbus_address,end=first+e.descriptor.modbus_words;
        if(address<first||address>=end)continue;
        const uint32_t mask=access==GMR_ACCESS_READ?e.descriptor.read_mask:e.descriptor.write_mask;
        if(!permitted(mask,actor))return GMR_DENIED;
        *out=e.descriptor.handle;
        *word_offset=static_cast<uint16_t>(address-first);
        if(revision)*revision=r->revision;
        if(descriptor)*descriptor=e.descriptor;
        return GMR_OK;
    }
    return GMR_NOT_FOUND;
}
gmr_result_t gmr_search(gmr_t *r,gmr_actor_t actor,const char *query,gmr_match_t mode,
                        gmr_handle_t after,gmr_handle_t *out,size_t cap,size_t *written)
{
    if(!r||!written||!actor_valid(actor)||!terminated(query,GMR_NAME_CAP)||
       mode<GMR_EXACT||mode>GMR_SUBSTRING||(cap&&!out))return GMR_BAD_ARGUMENT;
    std::lock_guard<std::mutex> lock(r->mutex);
    *written=0;
    for(size_t i=after;i<r->capacity&&*written<cap;i++){
        const auto &e=r->entries[i];const auto &d=e.descriptor;
        if(e.used&&permitted(d.read_mask,actor)&&
           (matches(d.name,query,mode)||matches(d.display_name,query,mode)||matches(d.group,query,mode)))
            out[(*written)++]=d.handle;
    }
    return GMR_OK;
}
gmr_result_t gmr_directory_page(gmr_t *r,gmr_actor_t actor,const char *query,gmr_match_t mode,
    gmr_handle_t after,const uint64_t *expected_revision,uint64_t now,
    gmr_directory_row_t *out,size_t cap,gmr_directory_page_t *page)
{
    if(!r||!out||!page||!actor_valid(actor)||!terminated(query,GMR_NAME_CAP)||
       mode<GMR_EXACT||mode>GMR_SUBSTRING||!cap||cap>GMR_DIRECTORY_PAGE_MAX||
       after>r->capacity||(after&&!expected_revision))return GMR_BAD_ARGUMENT;
    std::lock_guard<std::mutex> lock(r->mutex);
    if(expected_revision&&*expected_revision!=r->revision)return GMR_CONFLICT;
    gmr_directory_page_t p{};
    p.revision=r->revision;p.generation=r->generation;p.next_after=after;
    for(size_t i=0;i<r->capacity;i++){
        const auto &e=r->entries[i];const auto &d=e.descriptor;
        if(!e.used||!permitted(d.read_mask,actor)||
           !(matches(d.name,query,mode)||matches(d.display_name,query,mode)||
             matches(d.group,query,mode)))continue;
        p.total_matches++;
        if(d.handle<=after)continue;
        if(p.written==cap){p.has_more=true;continue;}
        auto &row=out[p.written++];
        row={};row.descriptor=d;row.sample=effective(e,now);
        row.name_index=2*d.handle-1;row.value_index=2*d.handle;
        row.age_known=row.sample.quality!=GMR_MISSING;
        if(row.age_known&&now>=row.sample.received_ms)
            row.age_ms=now-row.sample.received_ms;
        p.next_after=d.handle;
    }
    *page=p;
    return GMR_OK;
}
namespace {
gmr_result_t read_batch(gmr_t *r,gmr_actor_t actor,const gmr_handle_t *handles,size_t count,
                        uint64_t now,gmr_sample_t *out,gmr_versions_t *versions,
                        bool fenced,uint64_t expected_revision)
{
    if(!r||!actor_valid(actor)||(count&&(!handles||!out))||count>r->capacity)return GMR_BAD_ARGUMENT;
    std::lock_guard<std::mutex> lock(r->mutex);
    if(fenced&&expected_revision!=r->revision)return GMR_CONFLICT;
    for(size_t i=0;i<count;i++){
        Entry *e=nullptr;
        const auto result=get_read(r,actor,handles[i],&e);
        if(result!=GMR_OK)return result;
    }
    for(size_t i=0;i<count;i++)out[i]=effective(*r->find(handles[i]),now);
    if(versions)*versions=r->versions();
    return GMR_OK;
}
}
gmr_result_t gmr_read_batch(gmr_t *r,gmr_actor_t actor,const gmr_handle_t *handles,size_t count,
                            uint64_t now,gmr_sample_t *out,gmr_versions_t *versions)
{
    return read_batch(r,actor,handles,count,now,out,versions,false,0);
}
gmr_result_t gmr_read_batch_fenced(gmr_t *r,gmr_actor_t actor,const gmr_handle_t *handles,size_t count,
                                   uint64_t now,uint64_t expected_revision,gmr_sample_t *out,
                                   gmr_versions_t *versions)
{
    return read_batch(r,actor,handles,count,now,out,versions,true,expected_revision);
}
gmr_result_t gmr_read(gmr_t *r,gmr_actor_t actor,gmr_handle_t h,uint64_t now,gmr_sample_t *out)
{
    return gmr_read_batch(r,actor,&h,1,now,out,nullptr);
}
namespace {
gmr_result_t write_batch(gmr_t *r,gmr_actor_t actor,const gmr_update_t *updates,size_t count,
                         bool fenced,uint64_t expected_revision)
{
    if(!r||!actor_valid(actor)||(count&&!updates)||count>r->capacity)return GMR_BAD_ARGUMENT;
    std::lock_guard<std::mutex> lock(r->mutex);
    if(fenced&&expected_revision!=r->revision)return GMR_CONFLICT;
    // Two passes under one lock: reject the entire batch before making changes.
    for(size_t i=0;i<count;i++){
        const auto &u=updates[i];
        const Entry *e=r->find(u.handle);
        if(!e)return GMR_NOT_FOUND;
        if(!permitted(e->descriptor.write_mask,actor))return GMR_DENIED;
        for(size_t j=0;j<i;j++)if(updates[j].handle==u.handle)return GMR_CONFLICT;
        gmr_sample_t normalized{};
        const auto result=normalize(*e,u.sample,normalized);
        if(result!=GMR_OK)return result;
    }
    uint64_t gen=0;
    for(size_t i=0;i<count;i++){
        auto &e=*r->find(updates[i].handle);
        gmr_sample_t normalized{};
        (void)normalize(e,updates[i].sample,normalized);
        if(equal_sample(e.sample,normalized))continue;
        if(!gen)gen=++r->generation;
        e.sample=normalized;e.changed=gen;
    }
    return GMR_OK;
}
}
gmr_result_t gmr_write_batch(gmr_t *r,gmr_actor_t actor,const gmr_update_t *updates,size_t count)
{
    return write_batch(r,actor,updates,count,false,0);
}
gmr_result_t gmr_write_batch_fenced(gmr_t *r,gmr_actor_t actor,const gmr_update_t *updates,size_t count,
                                    uint64_t expected_revision)
{
    return write_batch(r,actor,updates,count,true,expected_revision);
}
gmr_result_t gmr_write(gmr_t *r,gmr_actor_t actor,gmr_handle_t h,const gmr_sample_t *sample)
{
    if(!sample)return GMR_BAD_ARGUMENT;
    const gmr_update_t u={h,*sample};
    return gmr_write_batch(r,actor,&u,1);
}
gmr_result_t gmr_read_logical(gmr_t *r,gmr_actor_t actor,uint32_t index,uint64_t now,gmr_logical_t *out)
{
    if(!r||!out||!index||!actor_valid(actor))return GMR_BAD_ARGUMENT;
    std::lock_guard<std::mutex> lock(r->mutex);
    Entry *e=nullptr;
    const auto result=get_read(r,actor,(index-1)/2+1,&e);
    if(result!=GMR_OK)return result;
    *out={};out->is_name=(index%2)!=0;
    if(out->is_name)std::strcpy(out->name,e->descriptor.name);
    else out->sample=effective(*e,now);
    return GMR_OK;
}
gmr_result_t gmr_write_logical(gmr_t *r,gmr_actor_t actor,uint32_t index,const gmr_sample_t *sample)
{
    if(!r||!index||!sample||!actor_valid(actor))return GMR_BAD_ARGUMENT;
    if(index%2)return GMR_DENIED;
    return gmr_write(r,actor,index/2,sample);
}
gmr_result_t gmr_expire(gmr_t *r,uint64_t now)
{
    if(!r)return GMR_BAD_ARGUMENT;
    std::lock_guard<std::mutex> lock(r->mutex);
    uint64_t gen=0;
    for(size_t i=0;i<r->capacity;i++){
        auto &e=r->entries[i];
        if(!e.used||!expired(e,now))continue;
        if(!gen)gen=++r->generation;
        e.sample.quality=GMR_STALE;e.sample.value={};e.changed=gen;
    }
    return GMR_OK;
}
gmr_result_t gmr_changes_since(gmr_t *r,gmr_actor_t actor,uint64_t since,
                               gmr_handle_t *out,size_t cap,size_t *written,uint64_t *through)
{
    if(!r||!written||!through||!actor_valid(actor)||(cap&&!out))return GMR_BAD_ARGUMENT;
    std::lock_guard<std::mutex> lock(r->mutex);
    if(since>r->generation)return GMR_BAD_ARGUMENT;
    size_t n=0;
    for(size_t i=0;i<r->capacity;i++){
        const auto &e=r->entries[i];
        if(e.used&&e.changed>since&&permitted(e.descriptor.read_mask,actor))n++;
    }
    *written=n;
    if(n>cap)return GMR_BUFFER_TOO_SMALL;
    n=0;
    for(size_t i=0;i<r->capacity;i++){
        const auto &e=r->entries[i];
        if(e.used&&e.changed>since&&permitted(e.descriptor.read_mask,actor))out[n++]=e.descriptor.handle;
    }
    *through=r->generation;
    return GMR_OK;
}
}

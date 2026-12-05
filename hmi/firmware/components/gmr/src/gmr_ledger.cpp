#include "gmr_ledger.h"
#include <cstring>
#include <new>

namespace {
struct Slot {
    gmr_identity_t identity;
    bool active;
};
constexpr size_t header_size=24;
constexpr size_t crc_size=4;

bool name_ok(const char *s)
{
    if(!s||!s[0]||s[0]=='.')return false;
    char previous=0;
    for(size_t i=0;i<GMR_NAME_CAP;i++){
        const char c=s[i];
        if(!c)return previous!='.';
        if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_'||c=='-'||c=='.'))return false;
        if(c=='.'&&previous=='.')return false;
        if(c=='_'&&(previous==0||previous=='.'))return false;
        previous=c;
    }
    return false;
}
uint16_t words(gmr_type_t t)
{
    switch(t){
    case GMR_BOOL:return 1;
    case GMR_I32:case GMR_U32:case GMR_F32:return 2;
    case GMR_F64:return 4;
    case GMR_TEXT:return GMR_LEDGER_TEXT_WORDS;
    default:return 0;
    }
}
bool valid_config(const gmr_ledger_config_t &c)
{
    return c.first_handle&&c.first_handle<=GMR_MAX_CAPACITY&&c.slots&&
        c.slots<=GMR_MAX_CAPACITY-c.first_handle+1&&
        c.stride_words>=GMR_LEDGER_TEXT_WORDS&&
        static_cast<uint64_t>(c.base_address)+static_cast<uint64_t>(c.slots)*c.stride_words<=65536;
}
void put16(uint8_t *p,uint16_t v)
{
    p[0]=static_cast<uint8_t>(v>>8);p[1]=static_cast<uint8_t>(v);
}
uint16_t get16(const uint8_t *p)
{
    return static_cast<uint16_t>((uint16_t(p[0])<<8)|p[1]);
}
void put64(uint8_t *p,uint64_t v)
{
    for(size_t i=0;i<8;i++)p[7-i]=static_cast<uint8_t>(v>>(8*i));
}
uint64_t get64(const uint8_t *p)
{
    uint64_t v=0;
    for(size_t i=0;i<8;i++)v=(v<<8)|p[i];
    return v;
}
uint32_t crc32(const uint8_t *p,size_t n)
{
    uint32_t v=0xffffffffu;
    for(size_t i=0;i<n;i++){
        v^=p[i];
        for(unsigned j=0;j<8;j++)v=(v>>1)^((v&1)?0xedb88320u:0);
    }
    return ~v;
}
void put32(uint8_t *p,uint32_t v)
{
    for(size_t i=0;i<4;i++)p[3-i]=static_cast<uint8_t>(v>>(8*i));
}
uint32_t get32(const uint8_t *p)
{
    uint32_t v=0;
    for(size_t i=0;i<4;i++)v=(v<<8)|p[i];
    return v;
}
}

struct gmr_ledger {
    gmr_ledger_config_t config{};
    uint64_t revision=0;
    size_t used=0;
    Slot *slots=nullptr;
    ~gmr_ledger(){delete[] slots;}
    size_t find(const char *name) const {
        for(size_t i=0;i<used;i++)if(!std::strcmp(slots[i].identity.name,name))return i;
        return used;
    }
};

namespace {
gmr_placement_t placement(const gmr_ledger &l,size_t i)
{
    const auto &s=l.slots[i];
    gmr_placement_t p{};
    p.identity=s.identity;p.active=s.active;
    p.handle=l.config.first_handle+static_cast<gmr_handle_t>(i);
    p.name_index=2*p.handle-1;p.value_index=2*p.handle;
    p.address=static_cast<uint16_t>(l.config.base_address+i*l.config.stride_words);
    p.words=words(s.identity.type);
    return p;
}
void assign(Slot &s,const gmr_identity_t &id)
{
    s={};std::strcpy(s.identity.name,id.name);s.identity.type=id.type;s.active=true;
}
}

extern "C" {

gmr_ledger_t *gmr_ledger_create(const gmr_ledger_config_t *c)
{
    if(!c||!valid_config(*c))return nullptr;
    auto *l=new(std::nothrow) gmr_ledger_t;
    if(!l)return nullptr;
    l->slots=new(std::nothrow) Slot[c->slots]{};
    if(!l->slots){delete l;return nullptr;}
    l->config=*c;
    return l;
}
void gmr_ledger_destroy(gmr_ledger_t *l){delete l;}
uint64_t gmr_ledger_revision(const gmr_ledger_t *l){return l?l->revision:0;}
size_t gmr_ledger_used(const gmr_ledger_t *l){return l?l->used:0;}
gmr_result_t gmr_ledger_get_range(const gmr_ledger_t *l,gmr_dynamic_range_t *out)
{
    if(!l||!out)return GMR_BAD_ARGUMENT;
    *out={l->config.first_handle,l->config.slots,l->config.base_address,l->config.stride_words};
    return GMR_OK;
}

gmr_result_t gmr_ledger_apply(gmr_ledger_t *l,uint64_t revision,const gmr_identity_t *items,size_t count)
{
    if(!l||!revision||(count&&!items))return GMR_BAD_ARGUMENT;
    if(revision<l->revision)return GMR_OUT_OF_ORDER;
    if(count>l->config.slots)return GMR_CAPACITY;
    size_t new_count=0,active_count=0;
    for(size_t i=0;i<l->used;i++)if(l->slots[i].active)active_count++;
    // Validate the entire manifest before modifying any slot.
    for(size_t i=0;i<count;i++){
        if(!name_ok(items[i].name)||!words(items[i].type))return GMR_BAD_ARGUMENT;
        for(size_t j=0;j<i;j++)if(!std::strcmp(items[i].name,items[j].name))return GMR_CONFLICT;
        const size_t slot=l->find(items[i].name);
        if(slot==l->used){
            if(revision==l->revision)return GMR_CONFLICT;
            new_count++;
        }else if(l->slots[slot].identity.type!=items[i].type||
                 (revision==l->revision&&!l->slots[slot].active))return GMR_CONFLICT;
    }
    if(revision==l->revision)return count==active_count?GMR_OK:GMR_CONFLICT;
    if(new_count>l->config.slots-l->used)return GMR_CAPACITY;
    for(size_t i=0;i<l->used;i++)l->slots[i].active=false;
    for(size_t i=0;i<count;i++){
        const size_t slot=l->find(items[i].name);
        if(slot<l->used)l->slots[slot].active=true;
    }
    // Allocate new identities in canonical name order, independent of input
    // order. Bounded scans avoid a scratch heap or large stack allocation.
    const char *previous=nullptr;
    for(size_t j=0;j<count;j++){
        size_t best=count;
        for(size_t i=0;i<count;i++){
            if(previous&&std::strcmp(items[i].name,previous)<=0)continue;
            if(best==count||std::strcmp(items[i].name,items[best].name)<0)best=i;
        }
        // Preflight guarantees unique names and sufficient unused slots.
        previous=items[best].name;
        if(l->find(previous)==l->used)assign(l->slots[l->used++],items[best]);
    }
    l->revision=revision;
    return GMR_OK;
}
gmr_result_t gmr_ledger_find(const gmr_ledger_t *l,const char *name,gmr_placement_t *out)
{
    if(!l||!out||!name_ok(name))return GMR_BAD_ARGUMENT;
    const size_t i=l->find(name);
    if(i==l->used)return GMR_NOT_FOUND;
    *out=placement(*l,i);
    return GMR_OK;
}
gmr_result_t gmr_ledger_at(const gmr_ledger_t *l,size_t slot,gmr_placement_t *out)
{
    if(!l||!out)return GMR_BAD_ARGUMENT;
    if(slot>=l->used)return GMR_NOT_FOUND;
    *out=placement(*l,slot);
    return GMR_OK;
}
size_t gmr_ledger_encoded_size(const gmr_ledger_t *l)
{
    if(!l)return 0;
    size_t n=header_size+crc_size;
    for(size_t i=0;i<l->used;i++)n+=3+std::strlen(l->slots[i].identity.name);
    return n;
}
gmr_result_t gmr_ledger_encode(const gmr_ledger_t *l,uint8_t *out,size_t cap,size_t *written)
{
    if(!l||!written||(!out&&cap))return GMR_BAD_ARGUMENT;
    const size_t n=gmr_ledger_encoded_size(l);
    *written=n;
    if(cap<n)return GMR_BUFFER_TOO_SMALL;
    std::memcpy(out,"GMRL",4);
    put16(out+4,GMR_LEDGER_VERSION);
    put16(out+6,static_cast<uint16_t>(l->config.first_handle));
    put16(out+8,l->config.slots);
    put16(out+10,l->config.base_address);
    put16(out+12,l->config.stride_words);
    put16(out+14,static_cast<uint16_t>(l->used));
    put64(out+16,l->revision);
    size_t pos=header_size;
    for(size_t i=0;i<l->used;i++){
        const auto &s=l->slots[i];
        const size_t len=std::strlen(s.identity.name);
        out[pos++]=static_cast<uint8_t>(s.identity.type);
        out[pos++]=s.active?1:0;
        out[pos++]=static_cast<uint8_t>(len);
        std::memcpy(out+pos,s.identity.name,len);pos+=len;
    }
    put32(out+pos,crc32(out,pos));
    return GMR_OK;
}
gmr_ledger_t *gmr_ledger_decode(const uint8_t *bytes,size_t size,gmr_result_t *result)
{
    if(!result)return nullptr;
    *result=GMR_BAD_ARGUMENT;
    if(!bytes||size<header_size+crc_size||
       size>header_size+crc_size+GMR_MAX_CAPACITY*(3+GMR_NAME_CAP-1)||
       std::memcmp(bytes,"GMRL",4)||get16(bytes+4)!=GMR_LEDGER_VERSION||
       get32(bytes+size-crc_size)!=crc32(bytes,size-crc_size))return nullptr;
    const gmr_ledger_config_t config{get16(bytes+6),get16(bytes+8),get16(bytes+10),get16(bytes+12)};
    const size_t used=get16(bytes+14);
    const uint64_t revision=get64(bytes+16);
    if(!valid_config(config)||used>config.slots||(used&&!revision))return nullptr;
    auto *l=gmr_ledger_create(&config);
    if(!l){*result=GMR_CAPACITY;return nullptr;}
    size_t pos=header_size;
    const size_t end=size-crc_size;
    for(size_t i=0;i<used;i++){
        if(end-pos<3){delete l;return nullptr;}
        gmr_identity_t id{};
        const uint8_t raw_type=bytes[pos++];
        const uint8_t active=bytes[pos++];
        const size_t len=bytes[pos++];
        if(raw_type<GMR_BOOL||raw_type>GMR_TEXT||active>1||!len||
           len>=GMR_NAME_CAP||len>end-pos||
           std::memchr(bytes+pos,0,len)){delete l;return nullptr;}
        id.type=static_cast<gmr_type_t>(raw_type);
        std::memcpy(id.name,bytes+pos,len);pos+=len;
        if(!name_ok(id.name)||l->find(id.name)!=l->used){delete l;return nullptr;}
        assign(l->slots[l->used],id);
        l->slots[l->used++].active=active!=0;
    }
    if(pos!=end){delete l;return nullptr;}
    l->revision=revision;
    *result=GMR_OK;
    return l;
}
}

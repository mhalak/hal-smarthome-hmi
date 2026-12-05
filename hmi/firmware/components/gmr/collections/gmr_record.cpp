#include "gmr_record.h"
#include <cstring>
#include <limits>
#include <memory>
#include <new>

static_assert(sizeof(float)==4&&sizeof(double)==8&&
              std::numeric_limits<float>::is_iec559&&std::numeric_limits<double>::is_iec559,
              "durable floating point format requires IEEE-754");

namespace {
constexpr size_t header_size=20,crc_size=4;
uint32_t crc32(const uint8_t *p,size_t n)
{
    uint32_t v=0xffffffffu;
    for(size_t i=0;i<n;i++){
        v^=p[i];
        for(unsigned j=0;j<8;j++)v=(v>>1)^((v&1)?0xedb88320u:0);
    }
    return ~v;
}
struct Writer {
    uint8_t *data;
    size_t pos=0;
    void bytes(const void *p,size_t n){
        if(data&&n)std::memcpy(data+pos,p,n);
        pos+=n;
    }
    void integer(uint64_t v,unsigned n){
        for(unsigned i=n;i>0;i--){
            const uint8_t b=static_cast<uint8_t>(v>>(8*(i-1)));
            bytes(&b,1);
        }
    }
    void text(const char *s){
        const size_t n=std::strlen(s);
        integer(n,1);bytes(s,n);
    }
};
struct Reader {
    const uint8_t *data;
    size_t size,pos=0;
    bool ok=true;
    const uint8_t *take(size_t n){
        if(!ok||n>size-pos){ok=false;return nullptr;}
        const auto *p=data+pos;pos+=n;return p;
    }
    uint64_t integer(unsigned n){
        const auto *p=take(n);
        if(!p)return 0;
        uint64_t v=0;
        for(unsigned i=0;i<n;i++)v=(v<<8)|p[i];
        return v;
    }
    bool text(char *out,size_t cap){
        const size_t n=static_cast<size_t>(integer(1));
        if(!ok||n>=cap){ok=false;return false;}
        const auto *p=take(n);
        if(!p||(n&&std::memchr(p,0,n))){ok=false;return false;}
        if(n)std::memcpy(out,p,n);
        out[n]=0;
        return true;
    }
};
/* Inputs have already passed schema/manifest validation and uniqueness checks.
 * Canonical order is lexical by machine identity, regardless of input order. */
template<typename T,typename Key,typename Fn>
void sorted(const T *items,size_t count,Key key,Fn fn)
{
    const char *previous=nullptr;
    for(size_t j=0;j<count;j++){
        size_t best=count;
        for(size_t i=0;i<count;i++){
            const char *name=key(items[i]);
            if(previous&&std::strcmp(name,previous)<=0)continue;
            if(best==count||std::strcmp(name,key(items[best]))<0)best=i;
        }
        fn(items[best]);previous=key(items[best]);
    }
}
void write_meta(Writer &w,const gmr_collection_meta_t &m)
{
    w.text(m.id);w.integer(m.type,1);
    switch(m.type){
    case GMR_BOOL:w.integer(m.value.boolean,1);break;
    case GMR_I32:w.integer(static_cast<uint32_t>(m.value.i32),4);break;
    case GMR_U32:w.integer(m.value.u32,4);break;
    case GMR_F32:{
        uint32_t bits;std::memcpy(&bits,&m.value.f32,4);w.integer(bits,4);break;
    }
    case GMR_F64:{
        uint64_t bits;std::memcpy(&bits,&m.value.f64,8);w.integer(bits,8);break;
    }
    case GMR_TEXT:w.text(m.value.text);break;
    }
}
void write_manifest(Writer &w,const gmr_collection_manifest_t &m)
{
    sorted(m.entries,m.entry_count,[](const auto &e){return e.schema_id;},[&](const auto &e){
        w.text(e.schema_id);w.integer(e.schema_version,4);w.integer(e.instance_count,2);
        sorted(e.instances,e.instance_count,[](const auto &i){return i.id;},[&](const auto &i){
            w.text(i.id);w.text(i.label);w.integer(i.metadata_count,1);
            sorted(i.metadata,i.metadata_count,[](const auto &v){return v.id;},
                   [&](const auto &v){write_meta(w,v);});
        });
    });
}
bool read_meta(Reader &r,gmr_collection_meta_t &m)
{
    if(!r.text(m.id,sizeof m.id))return false;
    const auto t=r.integer(1);
    if(!r.ok||t<GMR_BOOL||t>GMR_TEXT)return false;
    m.type=static_cast<gmr_type_t>(t);
    switch(m.type){
    case GMR_BOOL:m.value.boolean=static_cast<uint8_t>(r.integer(1));break;
    case GMR_I32:{
        const uint32_t bits=static_cast<uint32_t>(r.integer(4));
        std::memcpy(&m.value.i32,&bits,4);break;
    }
    case GMR_U32:m.value.u32=static_cast<uint32_t>(r.integer(4));break;
    case GMR_F32:{
        const uint32_t bits=static_cast<uint32_t>(r.integer(4));
        std::memcpy(&m.value.f32,&bits,4);break;
    }
    case GMR_F64:{
        const uint64_t bits=r.integer(8);
        std::memcpy(&m.value.f64,&bits,8);break;
    }
    case GMR_TEXT:return r.text(m.value.text,sizeof m.value.text);
    }
    return r.ok;
}
gmr_result_t validate_pair(const gmr_collection_schema_t *schemas,size_t count,
                           const gmr_collection_manifest_t *m,const gmr_ledger_t *l)
{
    size_t n=0;
    const auto result=gmr_collection_restore(schemas,count,m,l,nullptr,0,&n);
    return result==GMR_BUFFER_TOO_SMALL?GMR_OK:result;
}
}

struct gmr_record {
    gmr_collection_manifest_t manifest{};
    gmr_collection_manifest_entry_t *entries=nullptr;
    gmr_ledger_t *ledger=nullptr;
    ~gmr_record(){
        if(entries){
            for(size_t i=0;i<manifest.entry_count;i++){
                auto &e=entries[i];
                if(e.instances){
                    for(size_t j=0;j<e.instance_count;j++)delete[] e.instances[j].metadata;
                    delete[] e.instances;
                }
            }
        }
        delete[] entries;
        gmr_ledger_destroy(ledger);
    }
};

extern "C" {

gmr_result_t gmr_record_encode(const gmr_collection_schema_t *schemas,size_t schema_count,
    const gmr_collection_manifest_t *m,const gmr_ledger_t *ledger,
    uint8_t *out,size_t cap,size_t *written)
{
    if(!written||(!out&&cap))return GMR_BAD_ARGUMENT;
    const auto checked=validate_pair(schemas,schema_count,m,ledger);
    if(checked!=GMR_OK)return checked;
    const size_t ledger_bytes=gmr_ledger_encoded_size(ledger);
    Writer sizing{nullptr};
    write_manifest(sizing,*m);
    const size_t total=header_size+ledger_bytes+sizing.pos+crc_size;
    if(total>GMR_RECORD_MAX_BYTES)return GMR_CAPACITY;
    if(cap<total){*written=total;return GMR_BUFFER_TOO_SMALL;}
    Writer w{out};
    w.bytes("GMRR",4);w.integer(GMR_RECORD_VERSION,2);w.integer(m->entry_count,2);
    w.integer(m->revision,8);w.integer(ledger_bytes,4);
    size_t encoded=0;
    const auto result=gmr_ledger_encode(ledger,out+w.pos,ledger_bytes,&encoded);
    if(result!=GMR_OK)return result;
    w.pos+=encoded;
    write_manifest(w,*m);
    w.integer(crc32(out,w.pos),4);
    *written=w.pos;
    return GMR_OK;
}

gmr_record_t *gmr_record_decode(const gmr_collection_schema_t *schemas,size_t schema_count,
    const uint8_t *bytes,size_t size,gmr_result_t *result)
{
    if(!result)return nullptr;
    *result=GMR_BAD_ARGUMENT;
    if(!schemas||!schema_count||schema_count>GMR_COLLECTION_MAX_SCHEMAS||
       !bytes||size<header_size+crc_size||size>GMR_RECORD_MAX_BYTES)return nullptr;
    Reader tail{bytes+size-crc_size,crc_size};
    if(tail.integer(4)!=crc32(bytes,size-crc_size))return nullptr;
    Reader r{bytes,size-crc_size};
    const auto *magic=r.take(4);
    if(!magic||std::memcmp(magic,"GMRR",4)||r.integer(2)!=GMR_RECORD_VERSION)return nullptr;
    const size_t entries=static_cast<size_t>(r.integer(2));
    const uint64_t revision=r.integer(8);
    const size_t ledger_bytes=static_cast<size_t>(r.integer(4));
    if(!r.ok||!revision||entries!=schema_count||!ledger_bytes)return nullptr;
    const auto *ledger_data=r.take(ledger_bytes);
    if(!ledger_data)return nullptr;
    std::unique_ptr<gmr_record> record(new(std::nothrow) gmr_record);
    if(!record){*result=GMR_CAPACITY;return nullptr;}
    gmr_result_t decoded=GMR_BAD_ARGUMENT;
    record->ledger=gmr_ledger_decode(ledger_data,ledger_bytes,&decoded);
    if(!record->ledger){*result=decoded;return nullptr;}
    if(gmr_ledger_revision(record->ledger)!=revision){*result=GMR_CONFLICT;return nullptr;}
    record->entries=new(std::nothrow) gmr_collection_manifest_entry_t[entries]{};
    if(!record->entries){*result=GMR_CAPACITY;return nullptr;}
    record->manifest={revision,record->entries,entries};
    size_t total_instances=0;
    for(size_t i=0;i<entries;i++){
        auto &e=record->entries[i];
        if(!r.text(e.schema_id,sizeof e.schema_id)||
           (i&&std::strcmp(record->entries[i-1].schema_id,e.schema_id)>=0))return nullptr;
        e.schema_version=static_cast<uint32_t>(r.integer(4));
        const size_t n=static_cast<size_t>(r.integer(2));
        if(!r.ok||n>GMR_MAX_CAPACITY-total_instances||n>(r.size-r.pos)/3)return nullptr;
        total_instances+=n;
        if(!n)continue;
        auto *instances=new(std::nothrow) gmr_collection_instance_t[n]{};
        if(!instances){*result=GMR_CAPACITY;return nullptr;}
        e.instances=instances;e.instance_count=n;
        for(size_t j=0;j<n;j++){
            auto &instance=instances[j];
            if(!r.text(instance.id,sizeof instance.id)||
               (j&&std::strcmp(instances[j-1].id,instance.id)>=0)||
               !r.text(instance.label,sizeof instance.label))return nullptr;
            const size_t count=static_cast<size_t>(r.integer(1));
            if(!r.ok||count>GMR_COLLECTION_MAX_METADATA||count>(r.size-r.pos)/3)return nullptr;
            if(!count)continue;
            auto *metadata=new(std::nothrow) gmr_collection_meta_t[count]{};
            if(!metadata){*result=GMR_CAPACITY;return nullptr;}
            instance.metadata=metadata;instance.metadata_count=count;
            for(size_t k=0;k<count;k++){
                if(!read_meta(r,metadata[k])||
                   (k&&std::strcmp(metadata[k-1].id,metadata[k].id)>=0))return nullptr;
            }
        }
    }
    if(!r.ok||r.pos!=r.size)return nullptr;
    *result=validate_pair(schemas,schema_count,&record->manifest,record->ledger);
    if(*result!=GMR_OK)return nullptr;
    return record.release();
}

void gmr_record_destroy(gmr_record_t *record){delete record;}
const gmr_collection_manifest_t *gmr_record_manifest(const gmr_record_t *record)
{
    return record?&record->manifest:nullptr;
}
const gmr_ledger_t *gmr_record_ledger(const gmr_record_t *record)
{
    return record?record->ledger:nullptr;
}
gmr_result_t gmr_record_descriptors(const gmr_record_t *record,
    const gmr_collection_schema_t *schemas,size_t schema_count,
    gmr_descriptor_t *out,size_t cap,size_t *written)
{
    if(!record)return GMR_BAD_ARGUMENT;
    return gmr_collection_restore(schemas,schema_count,&record->manifest,record->ledger,out,cap,written);
}
}

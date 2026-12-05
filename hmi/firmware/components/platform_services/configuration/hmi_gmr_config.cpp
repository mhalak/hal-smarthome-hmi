#include "hmi_gmr_config.h"
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <utility>

namespace {
struct LedgerDelete {void operator()(gmr_ledger_t *p) const {gmr_ledger_destroy(p);}};
struct RecordDelete {void operator()(gmr_record_t *p) const {gmr_record_destroy(p);}};
using Ledger=std::unique_ptr<gmr_ledger_t,LedgerDelete>;
using Record=std::unique_ptr<gmr_record_t,RecordDelete>;
using Bytes=std::unique_ptr<uint8_t[]>;
using Descriptors=std::unique_ptr<gmr_descriptor_t[]>;
enum class State { initial,ready,recovery };

bool same_range(const gmr_ledger_config_t &c,const gmr_dynamic_range_t &r)
{
    return c.first_handle==r.first_handle&&c.slots==r.slots&&
           c.base_address==r.base_address&&c.stride_words==r.stride_words;
}
hmi_gmr_config_status_t rejected(gmr_result_t r)
{
    return r==GMR_CAPACITY?HMI_GMR_CONFIG_CAPACITY:HMI_GMR_CONFIG_REJECTED;
}
}

struct hmi_gmr_config {
    gmr_t *registry=nullptr;
    const gmr_collection_schema_t *schemas=nullptr;
    size_t schema_count=0;
    gmr_ledger_config_t range{};
    const gmr_reserved_range_t *reserved=nullptr;
    size_t reserved_count=0;
    hmi_record_store_t store{};
    State state=State::initial;
    std::mutex publication;
    bool published=false;
    Ledger empty;
    Record active;
    Bytes active_bytes;
    size_t active_size=0;
    const gmr_ledger_t *ledger() const {
        return active?gmr_record_ledger(active.get()):empty.get();
    }
    hmi_gmr_config_status_t recovery(){
        state=State::recovery;
        return HMI_GMR_CONFIG_RECOVERY_REQUIRED;
    }
};

namespace {
gmr_result_t prepare(hmi_gmr_config &c,const gmr_record_t *candidate,
                     gmr_structural_token_t &token)
{
    const auto *ledger=candidate?gmr_record_ledger(candidate):c.empty.get();
    gmr_dynamic_range_t range{};
    auto result=gmr_ledger_get_range(ledger,&range);
    if(result!=GMR_OK)return result;
    if(!same_range(c.range,range))return GMR_CONFLICT;
    gmr_versions_t versions{};
    result=gmr_versions(c.registry,&versions);
    if(result!=GMR_OK)return result;
    result=gmr_collection_check_reservation(ledger,versions.capacity,c.reserved,c.reserved_count);
    if(result!=GMR_OK)return result;
    const size_t total=gmr_ledger_used(ledger);
    Descriptors descriptors(total?new(std::nothrow) gmr_descriptor_t[total]:nullptr);
    if(total&&!descriptors)return GMR_CAPACITY;
    size_t active=0,all=0;
    if(candidate){
        result=gmr_collection_restore_history(c.schemas,c.schema_count,gmr_record_manifest(candidate),
            ledger,descriptors.get(),total,&active,&all);
        if(result!=GMR_OK)return result;
        if(all!=total)return GMR_CONFLICT;
    }else if(total)return GMR_CONFLICT;
    return gmr_prepare_dynamic_history(c.registry,&range,versions.revision,
        descriptors.get(),active,total,&token);
}
bool activate(hmi_gmr_config &c,gmr_structural_token_t token)
{
    uint64_t revision=0;
    if(gmr_commit_dynamic(c.registry,token,&revision)==GMR_OK)return true;
    // Should be unreachable with exclusive structural ownership. Do not
    // acknowledge a durable record when live activation was not confirmed.
    (void)gmr_abort_dynamic(c.registry,token);
    return false;
}
/* Hold publication only during the allocation-free structural commit and
 * pointer exchange. Retired objects are destroyed after releasing the lock.
 * Readers never wait on storage I/O and see only confirmed configurations. */
bool publish(hmi_gmr_config &c,gmr_structural_token_t token,
             Record &record,Bytes &bytes,size_t size)
{
    Ledger retired_empty;
    {
        std::lock_guard<std::mutex> lock(c.publication);
        if(!activate(c,token))return false;
        if(record){
            c.active.swap(record);c.active_bytes.swap(bytes);c.active_size=size;
            c.empty.swap(retired_empty);
        }
        c.published=true;
    }
    return true;
}
}

extern "C" {
hmi_gmr_config_t *hmi_gmr_config_create(gmr_t *registry,
    const gmr_collection_schema_t *schemas,size_t schema_count,
    const gmr_ledger_config_t *range,const gmr_reserved_range_t *reserved,
    size_t reserved_count,const hmi_record_store_t *store)
{
    if(!registry||!schemas||!schema_count||schema_count>GMR_COLLECTION_MAX_SCHEMAS||
       !range||(reserved_count&&!reserved)||reserved_count>GMR_COLLECTION_MAX_RESERVED_RANGES||
       !store||!store->port||!store->port->read||!store->port->commit||
       !store->ns||!store->key||!store->max_bytes||
       store->max_bytes>GMR_RECORD_MAX_BYTES||store->max_bytes>HMI_STORAGE_MAX_RECORD_BYTES)
        return nullptr;
    std::unique_ptr<hmi_gmr_config> c(new(std::nothrow) hmi_gmr_config);
    if(!c)return nullptr;
    c->empty.reset(gmr_ledger_create(range));
    if(!c->empty)return nullptr;
    gmr_versions_t v{};
    if(gmr_versions(registry,&v)!=GMR_OK||
       gmr_collection_check_reservation(c->empty.get(),v.capacity,reserved,reserved_count)!=GMR_OK)
        return nullptr;
    // Validate the trusted schema even on first boot without a durable record.
    gmr_collection_manifest_entry_t entries[GMR_COLLECTION_MAX_SCHEMAS]{};
    for(size_t i=0;i<schema_count;i++){
        std::memcpy(entries[i].schema_id,schemas[i].id,sizeof entries[i].schema_id);
        entries[i].schema_version=schemas[i].version;
    }
    const gmr_collection_manifest_t empty_manifest{1,entries,schema_count};
    size_t n=0;
    if(gmr_collection_plan(schemas,schema_count,&empty_manifest,nullptr,0,&n)!=GMR_OK)return nullptr;
    c->registry=registry;c->schemas=schemas;c->schema_count=schema_count;c->range=*range;
    c->reserved=reserved;c->reserved_count=reserved_count;c->store=*store;
    return c.release();
}
void hmi_gmr_config_destroy(hmi_gmr_config_t *c){delete c;}
uint64_t hmi_gmr_config_revision(const hmi_gmr_config_t *c)
{
    return c&&c->active?gmr_record_manifest(c->active.get())->revision:0;
}
const gmr_collection_manifest_t *hmi_gmr_config_manifest(const hmi_gmr_config_t *c)
{
    return c&&c->active?gmr_record_manifest(c->active.get()):nullptr;
}
hmi_gmr_config_status_t hmi_gmr_config_boot(hmi_gmr_config_t *c)
{
    if(!c)return HMI_GMR_CONFIG_REJECTED;
    if(c->state==State::recovery)return HMI_GMR_CONFIG_RECOVERY_REQUIRED;
    if(c->state==State::ready)return HMI_GMR_CONFIG_UNCHANGED;
    Bytes scratch(new(std::nothrow) uint8_t[c->store.max_bytes]);
    if(!scratch)return HMI_GMR_CONFIG_CAPACITY;
    size_t size=0;
    const auto status=hmi_storage_read(c->store.port,c->store.ns,c->store.key,
        scratch.get(),c->store.max_bytes,&size);
    Record record;
    Bytes bytes;
    if(status==HMI_STORAGE_OK){
        gmr_result_t result=GMR_BAD_ARGUMENT;
        record.reset(gmr_record_decode(c->schemas,c->schema_count,scratch.get(),size,&result));
        if(!record)return c->recovery();
        bytes.reset(new(std::nothrow) uint8_t[size]);
        if(!bytes)return HMI_GMR_CONFIG_CAPACITY;
        std::memcpy(bytes.get(),scratch.get(),size);
    }else if(status!=HMI_STORAGE_NOT_FOUND)return c->recovery();
    scratch.reset();
    gmr_structural_token_t token=0;
    if(prepare(*c,record.get(),token)!=GMR_OK)return c->recovery();
    if(!publish(*c,token,record,bytes,size))return c->recovery();
    c->state=State::ready;
    return HMI_GMR_CONFIG_OK;
}
hmi_gmr_config_status_t hmi_gmr_config_apply(hmi_gmr_config_t *c,const gmr_collection_manifest_t *m)
{
    if(!c||!m)return HMI_GMR_CONFIG_REJECTED;
    if(c->state==State::recovery)return HMI_GMR_CONFIG_RECOVERY_REQUIRED;
    if(c->state!=State::ready)return HMI_GMR_CONFIG_NOT_READY;
    const auto previous=hmi_gmr_config_revision(c);
    if(!m->revision||m->revision<previous)return HMI_GMR_CONFIG_REJECTED;
    const bool same=m->revision==previous;
    Ledger staged;
    const gmr_ledger_t *ledger=c->ledger();
    if(!same){
        // Stage computes trusted descriptors and allocation history. Only the
        // ledger is retained here; full history is reconstructed from the
        // verified record for structural preparation.
        size_t count=0;
        auto result=gmr_collection_plan(c->schemas,c->schema_count,m,nullptr,0,&count);
        if(result!=GMR_OK&&result!=GMR_BUFFER_TOO_SMALL)return rejected(result);
        if(count>c->range.slots)return HMI_GMR_CONFIG_REJECTED;
        Descriptors descriptors(count?new(std::nothrow) gmr_descriptor_t[count]:nullptr);
        if(count&&!descriptors)return HMI_GMR_CONFIG_CAPACITY;
        gmr_ledger_t *candidate=nullptr;
        size_t written=0;
        result=gmr_collection_stage(c->schemas,c->schema_count,m,ledger,&candidate,
            descriptors.get(),count,&written);
        if(result!=GMR_OK)return rejected(result);
        staged.reset(candidate);ledger=staged.get();
    }
    size_t size=0;
    auto result=gmr_record_encode(c->schemas,c->schema_count,m,ledger,nullptr,0,&size);
    if(result!=GMR_BUFFER_TOO_SMALL)return rejected(result);
    if(size>c->store.max_bytes)return HMI_GMR_CONFIG_REJECTED;
    Bytes bytes(new(std::nothrow) uint8_t[size]);
    if(!bytes)return HMI_GMR_CONFIG_CAPACITY;
    result=gmr_record_encode(c->schemas,c->schema_count,m,ledger,bytes.get(),size,&size);
    if(result!=GMR_OK)return rejected(result);
    const hmi_record_view_t old{c->active_bytes.get(),c->active_size},next{bytes.get(),size};
    if(same&&(size!=old.size||std::memcmp(bytes.get(),old.bytes,size)))
        return HMI_GMR_CONFIG_REJECTED;
    Bytes scratch(new(std::nothrow) uint8_t[c->store.max_bytes]);
    if(!scratch)return HMI_GMR_CONFIG_CAPACITY;
    hmi_record_store_report_t report{};
    if(same){
        const auto outcome=hmi_record_store_reconcile(&c->store,old,next,scratch.get(),
            c->store.max_bytes,&report);
        return outcome==HMI_RECORD_NEW?HMI_GMR_CONFIG_UNCHANGED:c->recovery();
    }
    Record candidate(gmr_record_decode(c->schemas,c->schema_count,bytes.get(),size,&result));
    if(!candidate)return rejected(result);
    staged.reset();
    gmr_structural_token_t token=0;
    result=prepare(*c,candidate.get(),token);
    if(result!=GMR_OK)return rejected(result);
    // Everything needed for live activation is allocated and validated.
    // The GMR mutex is not held while the storage backend runs.
    const auto outcome=hmi_record_store_reconcile(&c->store,old,next,scratch.get(),
        c->store.max_bytes,&report);
    if(outcome==HMI_RECORD_NEW){
        if(!publish(*c,token,candidate,bytes,size))return c->recovery();
        return HMI_GMR_CONFIG_OK;
    }
    if(gmr_abort_dynamic(c->registry,token)!=GMR_OK)return c->recovery();
    if(outcome==HMI_RECORD_OLD)return HMI_GMR_CONFIG_STORAGE_OLD;
    return c->recovery();
}
gmr_result_t hmi_gmr_config_query(hmi_gmr_config_t *c,const char *id,
    size_t offset,const hmi_collection_page_t *expected,
    hmi_collection_row_t *out,size_t cap,hmi_collection_page_t *page)
{
    if(!c||!id||!*id||!out||!page||!cap||cap>HMI_COLLECTION_PAGE_MAX||
       (offset&&!expected))return GMR_BAD_ARGUMENT;
    size_t length=0;
    while(length<GMR_GROUP_CAP&&id[length])length++;
    if(length>=GMR_GROUP_CAP)return GMR_BAD_ARGUMENT;
    std::lock_guard<std::mutex> lock(c->publication);
    if(!c->published)return GMR_CONFLICT;
    const gmr_collection_schema_t *schema=nullptr;
    for(size_t i=0;i<c->schema_count;i++){
        if(!std::strcmp(c->schemas[i].id,id)){schema=&c->schemas[i];break;}
    }
    if(!schema)return GMR_NOT_FOUND;
    const auto *manifest=c->active?gmr_record_manifest(c->active.get()):nullptr;
    gmr_versions_t versions{};
    const auto result=gmr_versions(c->registry,&versions);
    if(result!=GMR_OK)return result;
    hmi_collection_page_t p{};
    p.manifest_revision=manifest?manifest->revision:0;
    p.registry_revision=versions.revision;p.schema_version=schema->version;
    if(expected&&(expected->manifest_revision!=p.manifest_revision||
                  expected->registry_revision!=p.registry_revision||
                  expected->schema_version!=p.schema_version))return GMR_CONFLICT;
    const gmr_collection_manifest_entry_t *entry=nullptr;
    if(manifest){
        for(size_t i=0;i<manifest->entry_count;i++){
            if(!std::strcmp(manifest->entries[i].schema_id,id)){
                entry=&manifest->entries[i];break;
            }
        }
        if(!entry)return GMR_CONFLICT;
    }
    p.total=entry?entry->instance_count:0;
    if(offset>p.total)return GMR_BAD_ARGUMENT;
    p.written=p.total-offset<cap?p.total-offset:cap;
    p.next_offset=offset+p.written;p.has_more=p.next_offset<p.total;
    for(size_t i=0;i<p.written;i++){
        const auto &instance=entry->instances[offset+i];
        auto &row=out[i];row={};
        std::memcpy(row.id,instance.id,sizeof row.id);
        std::memcpy(row.label,instance.label,sizeof row.label);
        row.metadata_count=instance.metadata_count;
        for(size_t j=0;j<row.metadata_count;j++)row.metadata[j]=instance.metadata[j];
    }
    *page=p;
    return GMR_OK;
}

}

#include "gmr_collections.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <new>

namespace {
constexpr uint32_t all_actors=GMR_LOCAL|GMR_TRANSPORT|GMR_SIMULATOR|GMR_SYSTEM;
bool terminated(const char *s,size_t cap)
{
    return std::memchr(s,0,cap)!=nullptr;
}
bool canonical(const char *s,size_t cap,bool dotted)
{
    if(!terminated(s,cap)||!*s||*s=='.')return false;
    char previous=0;
    for(;*s;s++){
        const char c=*s;
        if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_'||c=='-'||(dotted&&c=='.')))return false;
        if(c=='.'&&previous=='.')return false;
        if(c=='_'&&(previous==0||previous=='.'))return false;
        previous=c;
    }
    return previous!='.';
}
/* Reject malformed, overlong, surrogate and out-of-range UTF-8; labels cannot
 * contain ASCII or Unicode C1 controls. No normalization: labels are display
 * metadata, never identity. Units may be empty. */
bool utf8(const char *text,size_t cap,bool nonempty)
{
    if(!terminated(text,cap)||(nonempty&&!*text))return false;
    const auto *s=reinterpret_cast<const unsigned char *>(text);
    const size_t n=std::strlen(text);
    size_t i=0;
    while(i<n){
        uint32_t cp=s[i++];
        unsigned extra=0;
        uint32_t minimum=0;
        if(cp<=0x7f){}
        else if(cp>=0xc2&&cp<=0xdf){cp&=0x1f;extra=1;minimum=0x80;}
        else if(cp>=0xe0&&cp<=0xef){cp&=0x0f;extra=2;minimum=0x800;}
        else if(cp>=0xf0&&cp<=0xf4){cp&=0x07;extra=3;minimum=0x10000;}
        else return false;
        if(extra>n-i)return false;
        for(unsigned j=0;j<extra;j++){
            const unsigned char c=s[i++];
            if((c&0xc0)!=0x80)return false;
            cp=(cp<<6)|(c&0x3f);
        }
        if(cp<minimum||cp>0x10ffff||(cp>=0xd800&&cp<=0xdfff)||
           cp<0x20||(cp>=0x7f&&cp<=0x9f))return false;
    }
    return true;
}
bool field_valid(const gmr_collection_field_t &f)
{
    return canonical(f.id,sizeof f.id,false)&&utf8(f.unit,sizeof f.unit,false)&&
        f.type>=GMR_BOOL&&f.type<=GMR_TEXT&&
        !((f.read_mask|f.write_mask)&~all_actors)&&(f.read_mask|f.write_mask)&&
        (!f.range_enabled||(f.type!=GMR_BOOL&&f.type!=GMR_TEXT&&
          std::isfinite(f.min)&&std::isfinite(f.max)&&f.min<=f.max));
}
bool known_meta_type(gmr_type_t t)
{
    return t>=GMR_BOOL&&t<=GMR_TEXT;
}
gmr_result_t validate_metadata(const gmr_collection_schema_t &schema,
                               const gmr_collection_instance_t &instance)
{
    if(instance.metadata_count>schema.metadata_count||
       (instance.metadata_count&&!instance.metadata))return GMR_BAD_ARGUMENT;
    for(size_t i=0;i<instance.metadata_count;i++){
        const auto &m=instance.metadata[i];
        if(!canonical(m.id,sizeof m.id,false))return GMR_BAD_ARGUMENT;
        for(size_t j=0;j<i;j++)
            if(!std::strcmp(m.id,instance.metadata[j].id))return GMR_CONFLICT;
        const gmr_collection_meta_def_t *def=nullptr;
        for(size_t j=0;j<schema.metadata_count;j++)
            if(!std::strcmp(m.id,schema.metadata[j].id)){def=&schema.metadata[j];break;}
        if(!def)return GMR_NOT_FOUND;
        if(m.type!=def->type)return GMR_TYPE_MISMATCH;
        switch(m.type){
        case GMR_BOOL: if(m.value.boolean>1)return GMR_INVALID_VALUE;break;
        case GMR_I32:case GMR_U32:break;
        case GMR_F32: if(!std::isfinite(m.value.f32))return GMR_INVALID_VALUE;break;
        case GMR_F64: if(!std::isfinite(m.value.f64))return GMR_INVALID_VALUE;break;
        case GMR_TEXT: if(!utf8(m.value.text,sizeof m.value.text,false))return GMR_BAD_ARGUMENT;break;
        default:return GMR_TYPE_MISMATCH;
        }
    }
    for(size_t i=0;i<schema.metadata_count;i++){
        if(!schema.metadata[i].required)continue;
        bool found=false;
        for(size_t j=0;j<instance.metadata_count;j++)
            if(!std::strcmp(schema.metadata[i].id,instance.metadata[j].id)){found=true;break;}
        if(!found)return GMR_BAD_ARGUMENT;
    }
    return GMR_OK;
}
const gmr_collection_schema_t *find_schema(const gmr_collection_schema_t *schemas,size_t count,const char *id)
{
    for(size_t i=0;i<count;i++)if(!std::strcmp(schemas[i].id,id))return &schemas[i];
    return nullptr;
}
void identity(const gmr_collection_schema_t &schema,const gmr_collection_instance_t &instance,
              const gmr_collection_field_t &field,gmr_identity_t &out)
{
    out={};
    std::strcpy(out.name,schema.id);
    std::strcat(out.name,".");
    std::strcat(out.name,instance.id);
    std::strcat(out.name,".");
    std::strcat(out.name,field.id);
    out.type=field.type;
}
static_assert(GMR_GROUP_CAP-1+2*(GMR_COLLECTION_ID_CAP-1)+2<GMR_NAME_CAP,
              "collection names must fit canonical GMR name");
}

extern "C" gmr_result_t gmr_collection_plan(const gmr_collection_schema_t *schemas,size_t schema_count,
    const gmr_collection_manifest_t *m,gmr_identity_t *out,size_t cap,size_t *written)
{
    if(!schemas||!schema_count||!m||!m->revision||!written||(!out&&cap))return GMR_BAD_ARGUMENT;
    if(schema_count>GMR_COLLECTION_MAX_SCHEMAS)return GMR_CAPACITY;
    if(m->entry_count!=schema_count||!m->entries)return GMR_BAD_ARGUMENT;
    for(size_t i=0;i<schema_count;i++){
        const auto &s=schemas[i];
        if(!canonical(s.id,sizeof s.id,true)||!s.version||!s.fields||!s.field_count)return GMR_BAD_ARGUMENT;
        if(s.field_count>GMR_COLLECTION_MAX_FIELDS||
           s.metadata_count>GMR_COLLECTION_MAX_METADATA)return GMR_CAPACITY;
        if(s.metadata_count&&!s.metadata)return GMR_BAD_ARGUMENT;
        for(size_t j=0;j<s.metadata_count;j++){
            const auto &d=s.metadata[j];
            if(!canonical(d.id,sizeof d.id,false)||!known_meta_type(d.type))return GMR_BAD_ARGUMENT;
            for(size_t k=0;k<j;k++)
                if(!std::strcmp(d.id,s.metadata[k].id))return GMR_CONFLICT;
        }
        for(size_t j=0;j<i;j++)if(!std::strcmp(s.id,schemas[j].id))return GMR_CONFLICT;
        for(size_t f=0;f<s.field_count;f++){
            if(!field_valid(s.fields[f]))return GMR_BAD_ARGUMENT;
            for(size_t j=0;j<f;j++)if(!std::strcmp(s.fields[f].id,s.fields[j].id))return GMR_CONFLICT;
        }
    }
    size_t count=0;
    for(size_t i=0;i<m->entry_count;i++){
        const auto &e=m->entries[i];
        if(!canonical(e.schema_id,sizeof e.schema_id,true)||(e.instance_count&&!e.instances))return GMR_BAD_ARGUMENT;
        for(size_t j=0;j<i;j++)if(!std::strcmp(e.schema_id,m->entries[j].schema_id))return GMR_CONFLICT;
        const auto *s=find_schema(schemas,schema_count,e.schema_id);
        if(!s)return GMR_NOT_FOUND;
        if(e.schema_version!=s->version)return GMR_CONFLICT;
        if(e.instance_count>(GMR_MAX_CAPACITY-count)/s->field_count)return GMR_CAPACITY;
        count+=e.instance_count*s->field_count;
        for(size_t j=0;j<e.instance_count;j++){
            const auto &instance=e.instances[j];
            if(!canonical(instance.id,sizeof instance.id,false)||
               !utf8(instance.label,sizeof instance.label,true))return GMR_BAD_ARGUMENT;
            for(size_t k=0;k<j;k++)if(!std::strcmp(instance.id,e.instances[k].id))return GMR_CONFLICT;
            const auto meta=validate_metadata(*s,instance);
            if(meta!=GMR_OK)return meta;
        }
    }
    // Complete validation precedes any output writes. Unique schemas and
    // single-segment instance/field IDs imply unique canonical identities.
    if(cap<count){*written=count;return GMR_BUFFER_TOO_SMALL;}
    size_t n=0;
    for(size_t i=0;i<m->entry_count;i++){
        const auto &e=m->entries[i];
        const auto &s=*find_schema(schemas,schema_count,e.schema_id);
        for(size_t j=0;j<e.instance_count;j++)
            for(size_t f=0;f<s.field_count;f++)identity(s,e.instances[j],s.fields[f],out[n++]);
    }
    if(n>1)std::sort(out,out+n,[](const gmr_identity_t &a,const gmr_identity_t &b){return std::strcmp(a.name,b.name)<0;});
    *written=n;
    return GMR_OK;
}

namespace {
bool display_fits(const gmr_collection_instance_t &instance,const gmr_collection_field_t &field)
{
    return std::strlen(instance.label)+3+std::strlen(field.id)<GMR_DISPLAY_CAP;
}
gmr_descriptor_t descriptor(const gmr_collection_schema_t &schema,const gmr_collection_instance_t &instance,
                            const gmr_collection_field_t &field,const gmr_placement_t &placement)
{
    gmr_descriptor_t d{};
    d.handle=placement.handle;
    std::strcpy(d.name,placement.identity.name);
    std::strcpy(d.display_name,instance.label);
    std::strcat(d.display_name," / ");
    std::strcat(d.display_name,field.id);
    std::strcpy(d.group,schema.id);
    std::strcpy(d.owner,schema.id);
    std::strcpy(d.unit,field.unit);
    d.type=field.type;d.read_mask=field.read_mask;d.write_mask=field.write_mask;
    d.max_age_ms=field.max_age_ms;d.range_enabled=field.range_enabled;
    if(field.range_enabled){d.min=field.min;d.max=field.max;}
    // TEXT still has a stable reserved ledger slot but no supported value wire encoding.
    if(field.type!=GMR_TEXT){
        d.modbus_mapped=true;d.modbus_address=placement.address;d.modbus_words=placement.words;
    }
    return d;
}
}

extern "C" gmr_result_t gmr_collection_stage(const gmr_collection_schema_t *schemas,size_t schema_count,
    const gmr_collection_manifest_t *m,const gmr_ledger_t *active,
    gmr_ledger_t **candidate,gmr_descriptor_t *out,size_t cap,size_t *written)
{
    if(!active||!candidate||*candidate||!written||(!out&&cap))return GMR_BAD_ARGUMENT;
    size_t count=0;
    const auto sizing=gmr_collection_plan(schemas,schema_count,m,nullptr,0,&count);
    if(sizing!=GMR_OK&&sizing!=GMR_BUFFER_TOO_SMALL)return sizing;
    const auto previous=gmr_ledger_revision(active);
    if(m->revision<previous)return GMR_OUT_OF_ORDER;
    if(m->revision==previous)return GMR_CONFLICT;
    // Inputs validated by plan. Reject descriptor label overflow before staging.
    for(size_t i=0;i<m->entry_count;i++){
        const auto &e=m->entries[i];const auto &s=*find_schema(schemas,schema_count,e.schema_id);
        for(size_t j=0;j<e.instance_count;j++)
            for(size_t f=0;f<s.field_count;f++)
                if(!display_fits(e.instances[j],s.fields[f]))return GMR_INVALID_VALUE;
    }
    if(cap<count){*written=count;return GMR_BUFFER_TOO_SMALL;}
    std::unique_ptr<gmr_identity_t[]> ids(count?new(std::nothrow) gmr_identity_t[count]:nullptr);
    if(count&&!ids)return GMR_CAPACITY;
    size_t planned=0;
    auto result=gmr_collection_plan(schemas,schema_count,m,ids.get(),count,&planned);
    if(result!=GMR_OK)return result;
    // Clone through the existing canonical codec, preserving all tombstones.
    const size_t bytes=gmr_ledger_encoded_size(active);
    std::unique_ptr<uint8_t[]> buffer(new(std::nothrow) uint8_t[bytes]);
    if(!buffer)return GMR_CAPACITY;
    size_t encoded=0;
    result=gmr_ledger_encode(active,buffer.get(),bytes,&encoded);
    if(result!=GMR_OK)return result;
    std::unique_ptr<gmr_ledger_t,decltype(&gmr_ledger_destroy)> staged(
        gmr_ledger_decode(buffer.get(),encoded,&result),&gmr_ledger_destroy);
    if(!staged)return result;
    buffer.reset();
    result=gmr_ledger_apply(staged.get(),m->revision,ids.get(),planned);
    if(result!=GMR_OK)return result;
    ids.reset();
    // Verify every placement before writing any caller-owned descriptor.
    // The staged ledger is private; the immutable inputs cannot change
    // between this preflight and the following materialization pass.
    for(size_t i=0;i<m->entry_count;i++){
        const auto &e=m->entries[i];const auto &s=*find_schema(schemas,schema_count,e.schema_id);
        for(size_t j=0;j<e.instance_count;j++)
            for(size_t f=0;f<s.field_count;f++){
                gmr_identity_t id{};identity(s,e.instances[j],s.fields[f],id);
                gmr_placement_t p{};
                result=gmr_ledger_find(staged.get(),id.name,&p);
                if(result!=GMR_OK)return result;
                if(!p.active||p.identity.type!=id.type)return GMR_CONFLICT;
            }
    }
    size_t n=0;
    for(size_t i=0;i<m->entry_count;i++){
        const auto &e=m->entries[i];const auto &s=*find_schema(schemas,schema_count,e.schema_id);
        for(size_t j=0;j<e.instance_count;j++)
            for(size_t f=0;f<s.field_count;f++){
                gmr_identity_t id{};identity(s,e.instances[j],s.fields[f],id);
                gmr_placement_t p{};
                (void)gmr_ledger_find(staged.get(),id.name,&p); // proved by preflight
                out[n++]=descriptor(s,e.instances[j],s.fields[f],p);
            }
    }
    if(n>1)std::sort(out,out+n,[](const gmr_descriptor_t &a,const gmr_descriptor_t &b){return a.handle<b.handle;});
    *written=n;*candidate=staged.release();
    return GMR_OK;
}

namespace {
bool intersects(uint64_t a,uint64_t ac,uint64_t b,uint64_t bc)
{
    return ac&&bc&&a<b+bc&&b<a+ac;
}
bool reserved_valid(const gmr_reserved_range_t &s,size_t capacity)
{
    return (s.handle_count||s.word_count)&&
        (s.handle_count?(s.first_handle&&uint64_t(s.first_handle)+s.handle_count<=uint64_t(capacity)+1):s.first_handle==0)&&
        (s.word_count?uint64_t(s.base_address)+s.word_count<=65536:s.base_address==0);
}
}

extern "C" gmr_result_t gmr_collection_check_reservation(const gmr_ledger_t *ledger,
    size_t registry_capacity,const gmr_reserved_range_t *reserved,size_t count)
{
    if(!ledger||!registry_capacity||registry_capacity>GMR_MAX_CAPACITY||
       (count&&!reserved))return GMR_BAD_ARGUMENT;
    if(count>GMR_COLLECTION_MAX_RESERVED_RANGES)return GMR_CAPACITY;
    gmr_dynamic_range_t range{};
    const auto result=gmr_ledger_get_range(ledger,&range);
    if(result!=GMR_OK)return result;
    if(uint64_t(range.first_handle)+range.slots>uint64_t(registry_capacity)+1)return GMR_CAPACITY;
    for(size_t i=0;i<count;i++){
        const auto &s=reserved[i];
        if(!reserved_valid(s,registry_capacity))return GMR_BAD_ARGUMENT;
        if(intersects(range.first_handle,range.slots,s.first_handle,s.handle_count)||
           intersects(range.base_address,uint64_t(range.slots)*range.stride_words,s.base_address,s.word_count))
            return GMR_CONFLICT;
        for(size_t j=0;j<i;j++){
            const auto &p=reserved[j];
            if(intersects(s.first_handle,s.handle_count,p.first_handle,p.handle_count)||
               intersects(s.base_address,s.word_count,p.base_address,p.word_count))return GMR_CONFLICT;
        }
    }
    return GMR_OK;
}

extern "C" gmr_result_t gmr_collection_restore(const gmr_collection_schema_t *schemas,size_t schema_count,
    const gmr_collection_manifest_t *m,const gmr_ledger_t *ledger,
    gmr_descriptor_t *out,size_t cap,size_t *written)
{
    if(!ledger||!m||!written||(!out&&cap))return GMR_BAD_ARGUMENT;
    if(m->revision!=gmr_ledger_revision(ledger))return GMR_CONFLICT;
    size_t count=0;
    const auto sizing=gmr_collection_plan(schemas,schema_count,m,nullptr,0,&count);
    if(sizing!=GMR_OK&&sizing!=GMR_BUFFER_TOO_SMALL)return sizing;
    size_t active=0;
    for(size_t i=0;i<gmr_ledger_used(ledger);i++){
        gmr_placement_t p{};
        const auto result=gmr_ledger_at(ledger,i,&p);
        if(result!=GMR_OK)return result;
        if(p.active)active++;
    }
    if(active!=count)return GMR_CONFLICT;
    for(size_t i=0;i<m->entry_count;i++){
        const auto &e=m->entries[i];const auto &s=*find_schema(schemas,schema_count,e.schema_id);
        for(size_t j=0;j<e.instance_count;j++){
            for(size_t f=0;f<s.field_count;f++){
                if(!display_fits(e.instances[j],s.fields[f]))return GMR_INVALID_VALUE;
                gmr_identity_t id{};identity(s,e.instances[j],s.fields[f],id);
                gmr_placement_t p{};
                if(gmr_ledger_find(ledger,id.name,&p)!=GMR_OK||!p.active||p.identity.type!=id.type)
                    return GMR_CONFLICT;
            }
        }
    }
    if(cap<count){*written=count;return GMR_BUFFER_TOO_SMALL;}
    size_t n=0;
    for(size_t i=0;i<m->entry_count;i++){
        const auto &e=m->entries[i];const auto &s=*find_schema(schemas,schema_count,e.schema_id);
        for(size_t j=0;j<e.instance_count;j++){
            for(size_t f=0;f<s.field_count;f++){
                gmr_identity_t id{};identity(s,e.instances[j],s.fields[f],id);
                gmr_placement_t p{};
                (void)gmr_ledger_find(ledger,id.name,&p);
                out[n++]=descriptor(s,e.instances[j],s.fields[f],p);
            }
        }
    }
    if(n>1)std::sort(out,out+n,[](const gmr_descriptor_t &x,const gmr_descriptor_t &y){return x.handle<y.handle;});
    *written=n;
    return GMR_OK;
}

namespace {
bool tombstone_descriptor(const gmr_collection_schema_t *schemas,size_t schema_count,
                          const gmr_placement_t &p,gmr_descriptor_t &out)
{
    for(size_t i=0;i<schema_count;i++){
        const auto &s=schemas[i];
        const size_t prefix=std::strlen(s.id);
        if(std::strncmp(p.identity.name,s.id,prefix)||p.identity.name[prefix]!='.')continue;
        const char *instance=p.identity.name+prefix+1;
        const char *dot=std::strchr(instance,'.');
        if(!dot||dot==instance||size_t(dot-instance)>=GMR_COLLECTION_ID_CAP)continue;
        const char *field=dot+1;
        gmr_collection_instance_t removed{};
        std::memcpy(removed.id,instance,size_t(dot-instance));
        if(!canonical(removed.id,sizeof removed.id,false))continue;
        std::strcpy(removed.label,"Removed");
        for(size_t j=0;j<s.field_count;j++){
            const auto &f=s.fields[j];
            if(std::strcmp(f.id,field))continue;
            if(f.type!=p.identity.type)return false;
            out=descriptor(s,removed,f,p);
            return true;
        }
    }
    return false;
}
}
extern "C" gmr_result_t gmr_collection_restore_history(const gmr_collection_schema_t *schemas,size_t schema_count,
    const gmr_collection_manifest_t *manifest,const gmr_ledger_t *ledger,
    gmr_descriptor_t *out,size_t cap,size_t *active_count,size_t *total_count)
{
    if(!active_count||!total_count||active_count==total_count||(!out&&cap))return GMR_BAD_ARGUMENT;
    size_t active=0;
    const auto checked=gmr_collection_restore(schemas,schema_count,manifest,ledger,nullptr,0,&active);
    if(checked!=GMR_OK&&checked!=GMR_BUFFER_TOO_SMALL)return checked;
    const size_t total=gmr_ledger_used(ledger);
    for(size_t i=0;i<total;i++){
        gmr_placement_t p{};
        const auto result=gmr_ledger_at(ledger,i,&p);
        if(result!=GMR_OK)return result;
        if(!p.active){
            gmr_descriptor_t ignored{};
            if(!tombstone_descriptor(schemas,schema_count,p,ignored))return GMR_CONFLICT;
        }
    }
    if(cap<total){*active_count=active;*total_count=total;return GMR_BUFFER_TOO_SMALL;}
    size_t written=0;
    const auto result=gmr_collection_restore(schemas,schema_count,manifest,ledger,out,cap,&written);
    if(result!=GMR_OK)return result;
    for(size_t i=0;i<total;i++){
        gmr_placement_t p{};
        (void)gmr_ledger_at(ledger,i,&p);
        if(!p.active)(void)tombstone_descriptor(schemas,schema_count,p,out[written++]);
    }
    *active_count=active;*total_count=total;
    return GMR_OK;
}

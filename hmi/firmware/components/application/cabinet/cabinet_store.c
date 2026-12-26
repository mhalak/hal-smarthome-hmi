/* CBI1 and CBI2 data-only USB import. The host resolves labels and search terms.
 * The panel owns only the index. Strings stay in mapped read-only flash. */
#include "cabinet_store.h"
#include "product_ui.h"
#include <stdlib.h>

enum { SLOT_BYTES=0x40000, HEADER=20, ROW_LIMIT=1024, LINK_LIMIT=64 };
typedef struct { const uint8_t *p,*end; } cursor_t;
static cab_catalog_t current;

static unsigned u16(const uint8_t *p)
{
    return (unsigned)p[0] | ((unsigned)p[1]<<8);
}
static uint32_t u32(const uint8_t *p)
{
    return u16(p) | ((uint32_t)u16(p+2)<<16);
}

static uint32_t crc32_bytes(uint32_t state,const uint8_t *p,size_t n)
{
    for(size_t i=0;i<n;++i){
        state^=p[i];
        for(unsigned j=0;j<8;j++)state=(state>>1)^((state&1)?0xedb88320u:0);
    }
    return state;
}

static uint32_t generation(const uint8_t *slot)
{
    if(memcmp(slot,"CBI1",4) && memcmp(slot,"CBI2",4))return 0;
    uint32_t length=u32(slot+8);
    unsigned count=u16(slot+12),rooms=u16(slot+14);
    if(!rooms || rooms>count || count>ROW_LIMIT || length>SLOT_BYTES-HEADER)return 0;
    uint32_t crc=crc32_bytes(UINT32_MAX,slot,16);
    crc=crc32_bytes(crc,slot+HEADER,length);
    return ~crc==u32(slot+16)?u32(slot+4):0;
}

/* Return false for a missing terminator, distinct from an absent field. */
static bool field(cursor_t *c,const char **out,bool nullable)
{
    const uint8_t *end=memchr(c->p,0,(size_t)(c->end-c->p));
    if(!end || end-c->p>2047)return false;
    *out=nullable && end==c->p?NULL:(const char *)c->p;
    c->p=end+1;
    return true;
}

static bool decode_row(cursor_t *c,cab_record_t *r,bool extended)
{
    if(c->end-c->p<6)return false;
    unsigned flags=u16(c->p),icon=c->p[2],metered=c->p[3],ups=c->p[4],links=c->p[5];
    if(flags>=512 || icon>CI_UNKNOWN || metered>CAB_YES || ups>CAB_YES || links>LINK_LIMIT)return false;
    c->p+=6;
    r->icon=(cab_icon_t)icon;
    r->metered=(cab_answer_t)metered;
    r->ups=(cab_answer_t)ups;
    r->input=flags&1;
    r->spare=flags&2;
    r->address_only=flags&4;
    r->motor=flags&8;
    r->light=flags&16;
    r->issue=flags&32;
    r->no_protection=flags&64;
    r->no_fid=flags&128;
    r->no_breaker=flags&256;
    const char **fields[]={&r->id,&r->address,&r->name,&r->room,&r->location,&r->terms,
        &r->relay,&r->phase,&r->fid,&r->breaker,&r->meter,&r->rating,&r->warning,
        &r->note,&r->source,&r->details};
    for(size_t i=0;i<sizeof fields/sizeof fields[0];i++)
        if(!field(c,fields[i],true))return false;
    if(extended && (!field(c,&r->supply,true) || !field(c,&r->voltage,true) ||
                    (r->supply && !r->voltage)))return false;
    if(!r->id || !r->name || !r->terms || !r->source ||
       (r->input && !r->address) || (r->relay && (!r->address || !strstr(r->address,"/O"))))return false;
    if(links){
        const char **ids=calloc(links,sizeof *ids);
        if(!ids)return false;
        r->links=ids;
        r->link_count=links;
        for(unsigned i=0;i<links;i++)if(!field(c,&ids[i],true) || !ids[i])return false;
    }
    return true;
}

void cab_store_release(cab_catalog_t *catalog)
{
    for(size_t i=0;i<catalog->count;i++)free((void *)catalog->rows[i].links);
    free((void *)catalog->rows);
    free((void *)catalog->rooms);
    *catalog=(cab_catalog_t){0};
}

static bool decode(cab_catalog_t *out,const uint8_t *slot)
{
    cursor_t c={slot+HEADER,slot+HEADER+u32(slot+8)};
    const char *revision;
    if(!field(&c,&revision,true) || !revision || strlen(revision)!=10)return false;
    unsigned count=u16(slot+12),room_count=u16(slot+14);
    cab_record_t *rows=calloc(count,sizeof *rows);
    const char **rooms=calloc(room_count,sizeof *rooms);
    if(!rows || !rooms){free(rows);free(rooms);return false;}
    cab_catalog_t result={revision,rows,count,rooms,room_count};
    for(unsigned i=0;i<room_count;i++)if(!field(&c,rooms+i,false))goto invalid;
    for(unsigned i=0;i<count;i++)if(!decode_row(&c,rows+i,slot[3]=='2'))goto invalid;
    if(c.p!=c.end)goto invalid;
    *out=result;
    return true;
invalid:
    cab_store_release(&result);
    return false;
}

bool cab_store_load(cab_catalog_t *out,const uint8_t *data,size_t size)
{
    if(!out || out->rows || !data || size!=2*SLOT_BYTES)return false;
    const uint8_t *a=data,*b=data+SLOT_BYTES;
    const uint32_t x=generation(a),y=generation(b);
    if(y>x && decode(out,b))return true;
    if(x && decode(out,a))return true;
    return y && y<=x && decode(out,b);
}

bool product_ui_load_cabinet(const uint8_t *data,size_t length)
{
    return cab_store_load(&current,data,length);
}

const cab_catalog_t *cab_store_current(void)
{
    return current.rows?&current:NULL;
}

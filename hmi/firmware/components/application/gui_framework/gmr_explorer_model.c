#include "gmr_explorer_model.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

void gmr_explorer_init(gmr_explorer_t *m)
{
    if(m)memset(m,0,sizeof *m);
}
static void restart(gmr_explorer_t *m)
{
    m->depth=0;m->cursors[0]=0;m->have_page=false;
    memset(&m->page,0,sizeof m->page);
}
bool gmr_explorer_query(gmr_explorer_t *m,const char *q,bool contains)
{
    if(!m||!q)return false;
    size_t len=0;
    while(len<GMR_NAME_CAP&&q[len])len++;
    if(len>=GMR_NAME_CAP)return false;
    gmr_handle_t id=0;
    if(q[0]=='#'){
        if(len<2)return false;
        for(size_t i=1;i<len;i++){
            if(q[i]<'0'||q[i]>'9')return false;
            id=id*10u+(unsigned)(q[i]-'0');
            if(id>GMR_MAX_CAPACITY)return false;
        }
        if(!id)return false;
    }
    memmove(m->query,q,len+1);m->contains=contains;m->id=id;
    m->exact=!contains&&len!=0;
    restart(m);
    return true;
}
static gmr_result_t read_page(gmr_explorer_t *m,gmr_t *r,uint64_t now)
{
    const uint64_t *rev=m->have_page?&m->page.revision:NULL;
    gmr_directory_page_t page={0};
    gmr_result_t status;
    if(m->id){
        gmr_versions_t v;
        status=gmr_versions(r,&v);
        if(status!=GMR_OK)return status;
        if(rev&&*rev!=v.revision)return GMR_CONFLICT;
        page.revision=v.revision;page.generation=v.generation;
        if(m->id<=v.capacity){
            status=gmr_directory_page(r,GMR_LOCAL,"",GMR_PREFIX,m->id-1,&v.revision,now,m->rows,1,&page);
            if(status!=GMR_OK)return status;
            if(!page.written||m->rows[0].descriptor.handle!=m->id)page.written=0;
            page.total_matches=page.written;page.has_more=false;
            page.next_after=page.written?m->id:0;
        }
    }else{
        const gmr_match_t mode=m->exact?GMR_EXACT:GMR_SUBSTRING;
        status=gmr_directory_page(r,GMR_LOCAL,m->query,mode,m->cursors[m->depth],rev,now,
                                  m->rows,GMR_EXPLORER_ROWS,&page);
        if(status!=GMR_OK)return status;
        if(!m->have_page&&m->exact&&!page.total_matches){
            m->exact=false;
            status=gmr_directory_page(r,GMR_LOCAL,m->query,GMR_SUBSTRING,0,&page.revision,now,
                                      m->rows,GMR_EXPLORER_ROWS,&page);
            if(status!=GMR_OK)return status;
        }
    }
    m->page=page;m->have_page=true;
    return GMR_OK;
}
gmr_result_t gmr_explorer_refresh(gmr_explorer_t *m,gmr_t *r,uint64_t now)
{
    if(!m)return GMR_BAD_ARGUMENT;
    gmr_result_t result=r?read_page(m,r,now):GMR_BAD_ARGUMENT;
    if(result==GMR_CONFLICT){
        restart(m);m->exact=!m->contains&&m->query[0]!=0;
        result=read_page(m,r,now);
    }
    if(result!=GMR_OK){restart(m);m->exact=!m->contains&&m->query[0]!=0;}
    return result;
}
gmr_result_t gmr_explorer_next(gmr_explorer_t *m,gmr_t *r,uint64_t now)
{
    if(!m||!m->have_page||!m->page.has_more||m->depth+1>=GMR_EXPLORER_PAGES)return GMR_BAD_ARGUMENT;
    m->cursors[++m->depth]=m->page.next_after;
    return gmr_explorer_refresh(m,r,now);
}
gmr_result_t gmr_explorer_previous(gmr_explorer_t *m,gmr_t *r,uint64_t now)
{
    if(!m||!m->have_page||!m->depth)return GMR_BAD_ARGUMENT;
    m->depth--;
    return gmr_explorer_refresh(m,r,now);
}
const char *gmr_explorer_quality(gmr_quality_t q)
{
    switch(q){
    case GMR_MISSING:return "MISSING";case GMR_VALID:return "VALID";
    case GMR_STALE:return "STALE";case GMR_INVALID:return "INVALID";
    default:return "UNKNOWN";
    }
}
const char *gmr_explorer_type(gmr_type_t t)
{
    switch(t){
    case GMR_BOOL:return "BOOL";case GMR_I32:return "I32";case GMR_U32:return "U32";
    case GMR_F32:return "F32";case GMR_F64:return "F64";case GMR_TEXT:return "TEXT";
    default:return "UNKNOWN";
    }
}
void gmr_explorer_value(const gmr_directory_row_t *row,char *out,size_t cap)
{
    if(!out||!cap)return;
    if(!row||row->sample.quality!=GMR_VALID){snprintf(out,cap,"--");return;}
    const gmr_sample_t *s=&row->sample;
    char value[GMR_TEXT_CAP+32];
    switch(s->type){
    case GMR_BOOL:snprintf(value,sizeof value,"%s",s->value.boolean?"true":"false");break;
    case GMR_I32:snprintf(value,sizeof value,"%" PRId32,s->value.i32);break;
    case GMR_U32:snprintf(value,sizeof value,"%" PRIu32,s->value.u32);break;
    case GMR_F32:snprintf(value,sizeof value,"%.9g",(double)s->value.f32);break;
    case GMR_F64:snprintf(value,sizeof value,"%.17g",s->value.f64);break;
    case GMR_TEXT:snprintf(value,sizeof value,"%s",s->value.text);break;
    default:snprintf(value,sizeof value,"--");break;
    }
    snprintf(out,cap,"%s%s%s",value,row->descriptor.unit[0]?" ":"",row->descriptor.unit);
}

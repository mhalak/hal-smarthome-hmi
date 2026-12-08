#include "task_load.h"
#include <string.h>

static bool is_idle(const char *name,unsigned *core)
{
    if(strncmp(name,"IDLE",4)!=0)return false;
    if(name[4]<'0'||name[4]>'0'+HMI_TASK_CORES-1||name[5])return false;
    *core=(unsigned)(name[4]-'0');
    return true;
}
static const hmi_task_sample_t *find(const hmi_task_sample_t *list,size_t count,const char *name)
{
    for(size_t i=0;i<count;i++)
        if(strncmp(list[i].name,name,HMI_TASK_NAME_CAP)==0)return &list[i];
    return NULL;
}
static void copy_name(char *to,const char *from)
{
    size_t n=0;
    while(n<HMI_TASK_NAME_CAP-1&&from[n]){to[n]=from[n];n++;}
    to[n]=0;
}
void hmi_task_load_compute(const hmi_task_sample_t *prev,size_t prev_count,
    const hmi_task_sample_t *cur,size_t cur_count,uint32_t total_delta,hmi_task_load_t *out)
{
    if(!out)return;
    memset(out,0,sizeof *out);
    if(!cur||!cur_count)return;
    for(size_t i=0;i<cur_count;i++){
        if(!out->stack_known||cur[i].stack_free_bytes<out->stack_min_free_bytes){
            out->stack_known=true;
            out->stack_min_free_bytes=cur[i].stack_free_bytes;
            copy_name(out->stack_min,cur[i].name);
        }
    }
    if(!prev||!prev_count||!total_delta)return;
    bool idle_seen[HMI_TASK_CORES]={false};
    uint8_t load[HMI_TASK_CORES]={0};
    uint32_t busiest_delta=0;
    for(size_t i=0;i<cur_count;i++){
        const hmi_task_sample_t *before=find(prev,prev_count,cur[i].name);
        if(!before)continue;                      /* task created since the last sample */
        const uint32_t delta=cur[i].runtime-before->runtime;
        unsigned core;
        if(is_idle(cur[i].name,&core)){
            const uint32_t idle=delta>total_delta?total_delta:delta;
            load[core]=(uint8_t)(100u-(uint32_t)(((uint64_t)idle*100u+total_delta/2)/total_delta));
            idle_seen[core]=true;
        }else if(delta>busiest_delta){
            busiest_delta=delta;
            copy_name(out->busiest,cur[i].name);
        }
    }
    for(unsigned c=0;c<HMI_TASK_CORES;c++)if(!idle_seen[c])return;
    out->cpu_known=true;
    for(unsigned c=0;c<HMI_TASK_CORES;c++)out->core_load_pct[c]=load[c];
    const uint32_t capped=busiest_delta>total_delta?total_delta:busiest_delta;
    out->busiest_pct=(uint8_t)(((uint64_t)capped*100u+total_delta/2)/total_delta);
    if(!busiest_delta)out->busiest[0]=0;
}
bool hmi_rate_per_s_x10(uint32_t previous,uint32_t current,uint64_t elapsed_ms,uint32_t *out)
{
    if(!out||!elapsed_ms||current<previous)return false;
    const uint64_t rate=((uint64_t)(current-previous)*10000u+elapsed_ms/2)/elapsed_ms;
    *out=rate>UINT32_MAX?UINT32_MAX:(uint32_t)rate;
    return true;
}

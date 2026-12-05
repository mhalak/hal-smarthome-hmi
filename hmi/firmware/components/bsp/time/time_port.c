#include "hmi_time_port.h"
bool hmi_time_read(const hmi_time_port_t *p,bool utc_trusted,hmi_time_sample_t *out)
{
    if(!p||!p->monotonic_ms||!out)return false;
    hmi_time_sample_t sample={0,false,0};
    if(!p->monotonic_ms(p->context,&sample.monotonic_ms))return false;
    int64_t utc=0;
    if(utc_trusted&&p->utc_ms&&p->utc_ms(p->context,&utc)&&utc>0){
        sample.utc_known=true;
        sample.utc_ms=utc;
    }
    *out=sample;
    return true;
}

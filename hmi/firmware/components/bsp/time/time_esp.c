#include "hmi_time_port.h"
#include "esp_timer.h"
#include <stddef.h>
#include <sys/time.h>
static bool monotonic_ms(void *context,uint64_t *out)
{
    (void)context;
    const int64_t us=esp_timer_get_time();
    if(us<0)return false;
    *out=(uint64_t)(us/1000);
    return true;
}
static bool utc_ms(void *context,int64_t *out)
{
    (void)context;
    struct timeval t;
    if(gettimeofday(&t,NULL)!=0||t.tv_sec<=0||t.tv_usec<0||t.tv_usec>=1000000)return false;
    const int64_t sec=(int64_t)t.tv_sec;
    const int64_t ms=(int64_t)t.tv_usec/1000;
    if(sec>(INT64_MAX-ms)/1000)return false;
    *out=sec*1000+ms;
    return true;
}
const hmi_time_port_t *hmi_time_esp(void)
{
    static const hmi_time_port_t p={NULL,monotonic_ms,utc_ms};
    return &p;
}

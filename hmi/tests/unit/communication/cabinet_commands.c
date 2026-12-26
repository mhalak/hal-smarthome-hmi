#include <assert.h>
#include <stdint.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "gmr_cabinet.h"
#include "vectors.inc"

enum { MQTT_USER_EVENT=5, ESP_OK=0, COMM_TOPIC_MAX=128 };
#define GATEWAY_STATE "fixture/protected/state"
#define A "R42","S21/O1"
#define TOPIC "hmi/demo/cabinet/v1/"
typedef int esp_mqtt_client_handle_t;
typedef struct {int client,event_id,msg_id;} esp_mqtt_event_t;
static int s_client=7,publishes,queued,failed;
static uint64_t now=1000;
static bool online=true,lock_busy;
static atomic_bool view_ready=true;
static gmr_cabinet_output_t sample;
static uint8_t sent[24];
static bool comm_service_running(void){return true;}
static uint64_t comm_service_now_ms(void){return now;}
static bool comm_service_try_valve_lock(void){return !lock_busy;}
static void comm_service_lock(void){}
static void comm_service_unlock(void){}
static bool valve_ready(void){return online;}
bool gmr_cabinet_sample(uint64_t ms,gmr_cabinet_output_t *s)
{
    assert(now==ms);
    *s=sample;
    return true;
}
static int esp_mqtt_dispatch_custom_event(int c,esp_mqtt_event_t *e)
{
    assert(c==s_client && e->event_id==MQTT_USER_EVENT && e->msg_id);
    return queued;
}
static int esp_mqtt_client_publish(int c,const char *t,const char *p,int n,int qos,int retain)
{
    assert(c==s_client && !strcmp(t,TOPIC "command") && n==24 && !qos && !retain);
    memcpy(sent,p,24);
    publishes++;
    return failed;
}
#include "comm_cabinet_v1.inc"

static void receive(const uint8_t *p)
{
    assert(cab_feedback(TOPIC "result",p,24,false));
}
static void open_popup(void)
{
    now+=100;
    sample=(gmr_cabinet_output_t){.flags=5,.session=0x01020304,.revision=0x05060708,
        .map_id=0xa0b0c0d0,.ids={42},.valid=1,.age_ms={20}};
    comm_cabinet_watch(A);
    assert(comm_cabinet_read(A).known && !comm_cabinet_set(A,true, sample.session));
}
static void ready(void)
{
    open_popup();
    receive(offer);
    assert(comm_cabinet_read(A).status==OUTPUT_READY);
    assert(!comm_cabinet_set(A,false, sample.session));
    assert(!comm_cabinet_set(A,true, sample.session+1));
    assert(!comm_cabinet_set(A,true, 0));
    assert(!comm_cabinet_set("R42","S21/O2",true, sample.session));
}
static void submit(void)
{
    ready();
    assert(comm_cabinet_set(A,true, sample.session));
    assert(!comm_cabinet_set(A,true, sample.session));
    cab_dispatch(s_client);
    cab_dispatch(s_client);
    assert(!memcmp(sent,command,sizeof sent));
}

static void watch_contention(void)
{
    ready();
    assert(comm_cabinet_set(A,true, sample.session));
    lock_busy=true;
    comm_cabinet_watch(A);
    assert(comm_cabinet_read(A).status==OUTPUT_OFFLINE);
    lock_busy=false;
    cab_dispatch(s_client); /* The previous popup's queue entry has been revoked. */
    assert(!publishes && !comm_cabinet_set(A,true, sample.session));
    assert(comm_cabinet_read("R42","S21/O2").status==OUTPUT_UNMAPPED);
    receive(offer); /* A different address must not install the delayed watch. */
    now+=200;
    const comm_output_t recovered=comm_cabinet_read(A);
    assert(recovered.known && recovered.read_only && recovered.status==OUTPUT_READ_ONLY);
    assert(!comm_cabinet_set(A,true, sample.session));
    sample.revision++;
    receive(offer);
    assert(comm_cabinet_read(A).status==OUTPUT_READ_ONLY);
    uint8_t fresh[sizeof offer];
    memcpy(fresh,offer,sizeof fresh);
    fresh[7]++; /* New view revision and ticket. */
    fresh[14]++;
    receive(fresh);
    assert(comm_cabinet_read(A).status==OUTPUT_READY);
    now+=200;
    assert(comm_cabinet_read(A).status==OUTPUT_READY);

    /* A close or a replacement while still busy cancels the pending watch. */
    lock_busy=true;
    comm_cabinet_watch(A);
    comm_cabinet_watch(NULL,NULL);
    lock_busy=false;
    assert(comm_cabinet_read(A).status==OUTPUT_UNMAPPED);
    lock_busy=true;
    comm_cabinet_watch(A);
    comm_cabinet_watch("R43","S21/O2");
    lock_busy=false;
    assert(comm_cabinet_read(A).status==OUTPUT_UNMAPPED);
    sample.ids[0]=43;
    assert(comm_cabinet_read("R43","S21/O2").status==OUTPUT_READ_ONLY);
    lock_busy=true;
    comm_cabinet_watch(A);
    comm_cabinet_watch("R43","way-too-long-for-an-address");
    lock_busy=false;
    assert(comm_cabinet_read(A).status==OUTPUT_UNMAPPED);
    assert(comm_cabinet_read("R43","way-too-long-for-an-address").status==OUTPUT_UNMAPPED);
#ifdef HMI_CABINET_ROUTES_FILE
    lock_busy=true;
    comm_cabinet_watch(A);
    comm_cabinet_watch("R503","S21/O1");
    lock_busy=false;
    assert(comm_cabinet_read(A).status==OUTPUT_UNMAPPED);
    assert(comm_cabinet_read("R503","S21/O1").status==OUTPUT_UNMAPPED);
    lock_busy=true;
    comm_cabinet_watch("R42","S31/O3");
    lock_busy=false;
    assert(comm_cabinet_read("R42","S31/O3").status==OUTPUT_UNMAPPED);
#endif
    assert(!publishes);
}

int main(void)
{
    cab_topics("demo");
    cab_authorized=true;
    cab_result_sub=17;
    assert(!cab_ack(16,true));
    assert(cab_ack(17,true));
    watch_contention();
#ifdef HMI_CABINET_ROUTES_FILE
    assert(comm_cabinet_water("R503","S31/O3"));
    assert(!comm_cabinet_water("R503","S31/O4"));
    comm_cabinet_watch("R503","S31/O3");
    assert(!comm_cabinet_set("R503","S31/O3",true, sample.session));
#endif
    open_popup();
    assert(!cab_feedback(TOPIC "other",offer,24,false));
    assert(cab_feedback(TOPIC "result",offer,24,true));
    assert(cab_feedback(TOPIC "result",offer,23,false));
    assert(cab_feedback(TOPIC "result",offer,25,false));
    assert(cab_feedback(TOPIC "result",NULL,24,false));
    uint8_t bad[24];
    for(unsigned i=0;i<24;i++){
        memcpy(bad,offer,24);
        if(i>=14 && i<22)memset(bad+14,0,8);
        else bad[i]^=2;
        receive(bad);
        assert(!comm_cabinet_set(A,true, sample.session));
    }
    sample.flags=1;receive(offer);assert(!comm_cabinet_set(A,true, sample.session));
    sample.flags=5;sample.valid=0;receive(offer);assert(!comm_cabinet_read(A).known);
    sample.valid=1;sample.age_ms[0]=1500;receive(offer);assert(!comm_cabinet_set(A,true, sample.session));
    sample.age_ms[0]=0;sample.on=1;receive(offer);assert(!comm_cabinet_set(A,false, sample.session));
    /* A still-live ticket bridges a measurement gap for the gesture only. */
    ready();
    now+=600;sample.age_ms[0]=1499;
    assert(!comm_cabinet_read(A).read_only);
    now++;sample.age_ms[0]=1500;
    assert(comm_cabinet_read(A).status==OUTPUT_REFRESHING);
    assert(comm_cabinet_read(A).read_only && !comm_cabinet_set(A,true, sample.session));
    sample.age_ms[0]=125;
    assert(comm_cabinet_read(A).status==OUTPUT_READY);
    sample.age_ms[0]=1700;sample.on=1;
    assert(comm_cabinet_read(A).status==OUTPUT_READ_ONLY);
    ready();now+=2000;sample.age_ms[0]=1550;
    assert(comm_cabinet_read(A).status==OUTPUT_READ_ONLY && !comm_cabinet_set(A,true, sample.session));
    ready();sample.age_ms[0]=1600;online=false;
    assert(comm_cabinet_read(A).status!=OUTPUT_REFRESHING);
    online=true;
    ready();sample.age_ms[0]=1600;sample.revision++;
    assert(comm_cabinet_read(A).status==OUTPUT_READ_ONLY);
    ready();sample.age_ms[0]=5000;
    assert(!comm_cabinet_read(A).known && !comm_cabinet_set(A,true, sample.session));
    ready();now+=2100;receive(offer);assert(!comm_cabinet_set(A,true, sample.session));
    ready();now+=1200;receive(offer);now+=900;
    memcpy(bad,offer,24);bad[14]++;
    receive(bad);
    assert(comm_cabinet_set(A,true, sample.session));
    comm_cabinet_watch(NULL,NULL);
    cab_dispatch(s_client);
    ready();assert(comm_cabinet_set(A,true, sample.session));sample.revision++;cab_dispatch(s_client);
    ready();assert(comm_cabinet_set(A,true, sample.session));sample.on=1;cab_dispatch(s_client);
    ready();assert(comm_cabinet_set(A,true, sample.session));now+=750;cab_dispatch(s_client);
    ready();queued=-1;assert(!comm_cabinet_set(A,true, sample.session));queued=0;
    ready();assert(comm_cabinet_set(A,true, sample.session));online=false;cab_dispatch(s_client);online=true;
    assert(publishes==0);
    submit();
    assert(publishes==1);
    memcpy(bad,accepted,24);bad[14]++;
    receive(bad);
    assert(comm_cabinet_read(A).status==OUTPUT_PENDING);
    receive(accepted);
    assert(comm_cabinet_read(A).status==OUTPUT_ACCEPTED && !comm_cabinet_read(A).on);
    now+=30;sample.on=1;sample.age_ms[0]=40;
    assert(comm_cabinet_read(A).status==OUTPUT_ACCEPTED);
    now+=500;sample.age_ms[0]=10;
    assert(comm_cabinet_read(A).status==OUTPUT_OBSERVED);
    assert(!comm_cabinet_set(A,false, sample.session));
    memcpy(bad,offer,24);bad[14]++;bad[22]=1;receive(bad);
    assert(comm_cabinet_set(A,false, sample.session));cab_dispatch(s_client);
    assert(!sent[22] && !sent[23] && publishes==2);
    submit();receive(rejected);assert(comm_cabinet_read(A).status==OUTPUT_REJECTED);
    submit();now+=8000;assert(comm_cabinet_read(A).status==OUTPUT_UNCONFIRMED);
    failed=-1;submit();assert(comm_cabinet_read(A).status==OUTPUT_UNCONFIRMED);
    ready();assert(comm_cabinet_set(A,true, sample.session));cab_disconnect();cab_dispatch(s_client);
    assert(publishes==5 && !comm_cabinet_set(A,true, sample.session));
    return 0;
}

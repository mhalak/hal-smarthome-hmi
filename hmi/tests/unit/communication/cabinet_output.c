#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <stdatomic.h>
#include <stdbool.h>
#define HMI_CABINET_ROUTES_FILE "test_routes.inc"
#define GATEWAY_STATE "fixture/protected/state"
#define GATEWAY_SET "fixture/protected/set"
#define MQTT_USER_EVENT 5
#define ESP_OK 0
typedef int esp_mqtt_client_handle_t;
typedef struct {int client,event_id,msg_id;} esp_mqtt_event_t;
static int s_client=7,events,sub,unsub,publishes,fail,queued;
static uint64_t now=1000;
static bool online=true;
static bool comm_service_running(void){return true;}
static uint64_t comm_service_now_ms(void){return now;}
static bool comm_service_try_valve_lock(void){return true;}
static void comm_service_lock(void){}
static void comm_service_unlock(void){}
static bool valve_ready(void){return online;}
static int esp_mqtt_dispatch_custom_event(int c,esp_mqtt_event_t *e)
{
    assert(c==s_client && e->event_id==MQTT_USER_EVENT && e->msg_id);
    events++;
    return queued;
}
static int esp_mqtt_client_subscribe_single(int c,const char *t,int q)
{
    assert(c==s_client && !q && t && !strchr(t,'#') && !strchr(t,'+'));
    return ++sub;
}
static int esp_mqtt_client_unsubscribe(int c,const char *t)
{
    assert(c==s_client && t);
    return ++unsub;
}
static int esp_mqtt_client_publish(int c,const char *t,const char *p,int n,int q,int retain)
{
    assert(c==s_client && !q && !retain && n==1 && !strcmp(t,"fixture/one/set") && *p=='1');
    publishes++;
    return fail;
}
#include "comm_cabinet.inc"

#define A "R501","S31/O1"
#define B "R502","S31/O2"
#define V "R503","S31/O3"
static void sample(const char *v,bool retained)
{
    assert(cab_feedback("fixture/one/state",v,strlen(v),retained));
}
static void open_light(void)
{
    comm_cabinet_watch(A);
    cab_dispatch(s_client);
    assert(cab_ack(sub,true));
    sample("0",true);
}
int main(void)
{
    assert(!comm_cabinet_water(A) && comm_cabinet_water(V));
    assert(!comm_cabinet_water("R503","S31/O4"));
    comm_cabinet_watch("R501","S31/O2");
    cab_dispatch(s_client);
    assert(!sub && !comm_cabinet_set(A,true, 0));
    comm_cabinet_watch("R504","S31/O4");
    cab_dispatch(s_client);
    assert(!sub && !comm_cabinet_set("R504","S31/O4",true, 0));
    comm_cabinet_watch(V);
    cab_dispatch(s_client);
    assert(!sub && !comm_cabinet_set(V,true, 0));
    cab_authorized=true;
    open_light();
    assert(sub==1 && !publishes && comm_cabinet_read(A).cached);
    assert(!comm_cabinet_read(A).known && !comm_cabinet_set(A,false, 0));
    assert(!comm_cabinet_set(B,true, 0) && !comm_cabinet_set(V,true, 0));
    sample("bad",false);
    assert(!comm_cabinet_set(A,true, 0));
    sample("0",false);
    assert(comm_cabinet_set(A,true, 0) && !comm_cabinet_set(A,true, 0));
    sample("1",false);
    cab_dispatch(s_client);
    assert(!publishes);
    comm_cabinet_watch(NULL,NULL);
    cab_dispatch(s_client);
    open_light();
    assert(comm_cabinet_set(A,true, 0));
    cab_dispatch(s_client);
    cab_dispatch(s_client);
    assert(publishes==1);
    sample("1",true);
    assert(comm_cabinet_read(A).status==OUTPUT_PENDING);
    sample("1",false);
    assert(comm_cabinet_read(A).status==OUTPUT_OBSERVED && comm_cabinet_read(A).on);
    now+=90000;
    assert(!comm_cabinet_set(A,false, 0));
    comm_cabinet_watch(B);
    cab_dispatch(s_client);
    assert(cab_ack(sub,false));
    assert(!comm_cabinet_set(B,true, 0));
    open_light();
    assert(comm_cabinet_set(A,true, 0));
    comm_cabinet_watch(NULL,NULL);
    cab_dispatch(s_client);
    assert(unsub>=2 && publishes==1);
    open_light();
    assert(comm_cabinet_set(A,true, 0));
    now+=1500;
    cab_dispatch(s_client);
    assert(publishes==1);
    comm_cabinet_watch(NULL,NULL);
    cab_dispatch(s_client);
    open_light();
    assert(comm_cabinet_set(A,true, 0));
    cab_dispatch(s_client);
    now+=11000;
    assert(comm_cabinet_read(A).status==OUTPUT_UNCONFIRMED);
    sample("1",false);
    assert(comm_cabinet_read(A).status==OUTPUT_UNCONFIRMED);
    cab_disconnect();
    assert(!comm_cabinet_set(A,true, 0));
    online=false;
    assert(!comm_cabinet_set(A,true, 0) && events && publishes==2);
    return 0;
}

"""Compile the same touch reducer and MQTT codec as the live firmware."""
import json
from pathlib import Path
import subprocess
import tempfile
import unittest

COMPONENTS = Path(__file__).resolve().parents[2] / "firmware/components"


class WaterDisarm(unittest.TestCase):
    def test_press_heartbeat_completion_and_cancellation(self):
        src = r'''
#include <assert.h>
#include <stdio.h>
#include "water_hold.h"
#include "water_button_frame.h"
static bool submit(uint32_t ms) {
    char body[192];
    uint8_t id[16]={1,2,3};
    assert(!water_button_format(body,4,id,ms,1800000000000LL+ms,false));
    assert(water_button_format(body,sizeof body,id,ms,1800000000000LL+ms,false));
    puts(body);
    if(ms>=5200){
        assert(water_button_format(body,sizeof body,id,ms,1800000000000LL+ms,true));
        puts(body);
    }
    return true;
}
static bool refuse(uint32_t ms){(void)ms;return false;}
int main(void){
    water_hold_t h={0};
    assert(!water_hold_begin(&h,0,refuse));
    assert(!h.active);
    assert(water_hold_begin(&h,100,submit));
    water_hold_step(&h,150,submit);
    water_hold_cancel(&h);
    water_hold_step(&h,5500,submit);
    assert(!h.active && !h.sent);
    assert(water_hold_begin(&h,8000,submit));
    water_hold_step(&h,9100,submit);
    assert(!h.active && !h.sent);
    assert(water_hold_begin(&h,11000,submit));
    water_hold_step(&h,11400,refuse);
    assert(!h.active && !h.sent);
    assert(water_hold_begin(&h,UINT32_MAX-2000,submit));
    for(unsigned t=20;t<=7200;t+=20)water_hold_step(&h,UINT32_MAX-2000+t,submit);
    assert(!h.active && h.sent);
    return 0;
}
'''
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work) / 'gesture'
            subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror',
                            '-I', COMPONENTS / 'application/water',
                            '-I', COMPONENTS / 'communication/src',
                            '-x', 'c', '-', '-o', exe], input=src, text=True, check=True)
            frames = [json.loads(x) for x in subprocess.check_output([exe], text=True).splitlines()]
        self.assertEqual([x['phase'] for x in frames[:3]], ['press'] * 3)
        frames = frames[3:]
        self.assertEqual([x['phase'] for x in frames], ['press'] + ['hold'] * 12 + ['complete', 'release'])
        for i, x in enumerate(frames):
            self.assertEqual(x['state'], 'OFF' if x['phase'] == 'release' else 'ON')
            self.assertEqual(x['v'], 1)
            self.assertEqual(x['id'], '010203' + '00' * 13)
            self.assertEqual(x['ts_ms'], 1800000000000 + x['ms'])
            self.assertEqual(x['ms'], min(i * 400, 5200))

    def test_driver_on_fake_queue_and_broker(self):
        driver = (COMPONENTS / 'communication/esp/comm_mqtt_driver.c').read_text()
        start = driver.index('typedef struct {', driver.index('#include "../src/water_button_frame.h"'))
        end = driver.index('#else', start)
        source = r'''
#include <assert.h>
#include <setjmp.h>
#include <stdatomic.h>
#include <string.h>
#include "water_button_frame.h"
#define pdTRUE 1
#define pdPASS 1
#define portMAX_DELAY 1
#define ESP_LOGW(tag, msg) ((void)0)
typedef void *QueueHandle_t;
static unsigned char slot[128];
static size_t used;
static int s_client=1, fail;
static atomic_bool s_broker_connected;
static jmp_buf done;
static uint64_t now;
static uint64_t comm_service_now_ms(void){return now;}
static void esp_fill_random(void *dst,size_t n){memset(dst,42,n);}
static void *xQueueCreate(int n,size_t size){assert(n==1 && size<=sizeof slot);used=size;return slot;}
static void vQueueDelete(void *q){(void)q;}
static int xTaskCreate(void (*run)(void *),const char *name,int stack,void *arg,int priority,void *task){
    (void)run;(void)name;(void)stack;(void)arg;(void)priority;(void)task;return 1;
}
static bool full;
static int xQueueSend(void *q,const void *e,int wait){
    assert(!wait);if(full)return 0;memcpy(q,e,used);full=true;return 1;
}
static int xQueueReceive(void *q,void *e,int wait){
    (void)wait;if(!full)longjmp(done,1);
    memcpy(e,q,used);full=false;return 1;
}
static int esp_mqtt_client_publish(int client,const char *topic,const char *data,int length,int qos,int retain){
    assert(client==1 && !strcmp(topic,"hmi/water/disarm_button"));
    assert(!length && !qos && !retain);
    if(fail)return -1;
    puts(data);return 0;
}
'''
        source += driver[start:end]
        source += r'''
static void flush(void){if(!setjmp(done))button_worker(NULL);}
int main(void){
    assert(!comm_service_water_button(0,100));
    s_broker_connected=true;
    assert(comm_service_water_button(0,100));
    assert(!comm_service_water_button(0,100));
    button_generation++;
    flush();
    assert(!comm_service_water_button(400,500));
    assert(comm_service_water_button(0,1000));
    now=300;
    flush();
    fail=1;
    assert(comm_service_water_button(0,2000));
    flush();
    fail=0;
    assert(comm_service_water_button(0,3000));
    flush();
    return 0;
}
'''
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work) / 'worker'
            subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror',
                            '-I', COMPONENTS / 'communication/src',
                            '-x', 'c', '-', '-o', exe], input=source, text=True, check=True)
            sent = json.loads(subprocess.check_output([exe], text=True))
        self.assertEqual((sent['phase'], sent['ts_ms']), ('press', 3000))

/* Synthetic pointer and clocks. No broker, hardware or direct equipment commands. */
#include <assert.h>
#include <stdio.h>
#include "product_ui.h"
#include "gateway_relay.h"

enum { VALVE, LV_EVENT_PRESSED, LV_EVENT_PRESSING, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST,
       LV_INDEV_TYPE_POINTER, LV_INDEV_STATE_PRESSED };
typedef int lv_event_t, lv_event_code_t, lv_indev_t, lv_point_t;
static int popup, selected, device, *hold_button = &device;
static bool pointer, down, inside, visible;
static uint32_t clock_ms, hold_started, hold_last, hold_pulse, hold_progress;
static uint32_t ring_origin;
static void reset_ring(void) { ring_origin = 0; }
static void drain_ring(uint32_t from) { ring_origin = from; }
static bool manual_on;
static int relay_state;
static bool holding, submit_failed, show_result, live_request, water_live, can_stop, can_disarm;
static product_valve_state_t valve_result;
static product_valve_command_t requested;
static uint32_t lv_tick_get(void) { return UINT32_MAX - 1000u + clock_ms; }
static int lv_event_get_code(lv_event_t *e) { return *e; }
static bool hmi_popup_visible(int *p) { return p == &popup && visible; }
static bool lv_obj_is_visible(int *p) { return p == hold_button && visible; }
static lv_indev_t *lv_indev_active(void) { return pointer ? &device : NULL; }
static int lv_indev_get_type(lv_indev_t *d) { return *d; }
#define lv_indev_get_state(d) (down ? LV_INDEV_STATE_PRESSED : 0)
static void lv_indev_get_point(lv_indev_t *d, lv_point_t *pt) { *pt = *d; }
static bool lv_obj_hit_test(int *p, lv_point_t *pt) { return p == hold_button && *pt == device && inside; }
void product_ui_note_input(void) {}
static void update_details(void) {}
static void update_hold(void) {}
static void pulse_waiting(bool on) { assert(!on); }

static gmr_water_t water;
static gateway_relay_t relay;
static unsigned starts, completed;
static bool record_frames;
static bool send_sample(product_valve_command_t cmd)
{
    comm_action_t action;
    switch(cmd) {
    case PRODUCT_VALVE_OPEN_PRESS: action = COMM_MAIN_VALVE_OPEN_PRESS; break;
    case PRODUCT_VALVE_HOLD: action = COMM_MAIN_VALVE_HOLD; break;
    case PRODUCT_VALVE_DISARM: action = COMM_MAIN_VALVE_DISARM; break;
    case PRODUCT_VALVE_RELEASE: action = COMM_MAIN_VALVE_RELEASE; break;
    default: assert(false); return false;
    }
    const uint64_t now = 200 + clock_ms + (cmd == PRODUCT_VALVE_RELEASE);
    if(!gateway_queue(&relay, &water, action, now)) return false;
    char frame[192];
    if(!gateway_button_take(&relay, &water, now, "11223344556677889900112233445566",
                            1800000000000ULL + now - 200, frame, sizeof frame)) return false;
    starts += cmd == PRODUCT_VALVE_OPEN_PRESS;
    completed += cmd == PRODUCT_VALVE_DISARM;
    if(record_frames) puts(frame);
    return true;
}
static const product_valve_port_t port = {.submit=send_sample, .supports_disarm=true, .live_request_only=true};
static const product_valve_port_t *valve_port;
static void poll_command(void) { valve_result = PRODUCT_VALVE_PENDING; }

#include "touch_callbacks.inc"

static void touch(int event, uint32_t ms)
{
    clock_ms = ms;
    hold_touch(&event);
}

static void reset(void)
{
    selected = VALVE;
    pointer = inside = down = visible = water_live = live_request = can_disarm = true;
    device = LV_INDEV_TYPE_POINTER;
    holding = submit_failed = show_result = record_frames = false;
    starts = completed = 0;
    reset_ring();
    valve_port = &port;
    valve_result = PRODUCT_VALVE_READY;
    water = (gmr_water_t){.state=GMR_WATER_LIVE, .relay=GMR_RELAY_OFF, .valid=GMR_WATER_FLOW,
        .leak=GMR_WATER_DRY, .group_leak=GMR_WATER_DRY, .protection=GMR_PROTECTION_ARMED};
    water.gateway.ready = water.gateway.locked = GMR_GUARD_YES;
    water.gateway.open_permitted = water.gateway.hmi_open_permitted = GMR_GUARD_YES;
    water.gateway.lock_pending = water.gateway.open_pending = GMR_GUARD_NO;
    relay = (gateway_relay_t){.subscribed=true, .known=true, .result_ready=true, .request_only=true};
}

int main(void)
{
    reset();
    record_frames = true;
    touch(LV_EVENT_PRESSED, 0);
    for(unsigned t=25; t<=6500; t+=25) touch(LV_EVENT_PRESSING,t);
    touch(LV_EVENT_RELEASED,6550);
    assert(starts==1 && completed==1 && !holding && show_result);
    assert(requested==PRODUCT_VALVE_DISARM && valve_result==PRODUCT_VALVE_PENDING);

    /* A nearly complete outline must never shorten the next request. */
    reset();
    touch(LV_EVENT_PRESSED,0);
    for(unsigned t=50; t<=4900; t+=50) touch(LV_EVENT_PRESSING,t);
    down=false;
    touch(LV_EVENT_RELEASED,4910);
    assert(!holding && !completed && ring_level()==4900);
    down=true;
    touch(LV_EVENT_PRESSED,4950);
    assert(holding && starts==2 && !hold_progress && ring_level()==4900);
    for(unsigned t=5000; t<10200; t+=50) {
        touch(LV_EVENT_PRESSING,t);
        assert(!completed && ring_level()<5000);
    }
    touch(LV_EVENT_PRESSING,10200);
    assert(completed==1 && !holding);

    for(int i=0; i<10; i++) {
        reset();
        switch(i) {
        case 0: pointer=false; break;
        case 1: down=false; break;
        case 2: inside=false; break;
        case 3: device=0; break;
        case 4: visible=false; break;
        case 5: valve_result=PRODUCT_VALVE_OFFLINE; break;
        case 6: valve_port=NULL; valve_result=PRODUCT_VALVE_OFFLINE; break;
        case 7: water.group_leak=GMR_WATER_WET; break;
        case 8: water.flow_lpm=1; break;
        case 9: water.gateway.hmi_open_permitted=GMR_GUARD_NO; break;
        }
        touch(LV_EVENT_PRESSED,0);
        assert(!holding && !starts && !completed);
    }
    for(int i=0; i<11; i++) {
        reset();
        touch(LV_EVENT_PRESSED,0);
        for(unsigned t=25; t<=5225; t+=25) touch(LV_EVENT_PRESSING,t);
        assert(holding && starts==1 && !completed);
        int e=LV_EVENT_PRESSING;
        switch(i) {
        case 0: pointer=false; break;
        case 1: down=false; break;
        case 2: inside=false; break;
        case 3: device=0; break;
        case 4: e=LV_EVENT_RELEASED; break;
        case 5: e=LV_EVENT_PRESS_LOST; break;
        case 6: water_live=false; break;
        case 7: water.group_leak=GMR_WATER_WET; break;
        case 8: water.gateway.hmi_open_permitted=GMR_GUARD_NO; break;
        case 9: gateway_disconnect(&relay); break;
        case 10: water.state=GMR_WATER_HELD; break;
        }
        touch(e,5250);
        assert(!holding && !completed);
        pointer=down=inside=water_live=true;
        device=LV_INDEV_TYPE_POINTER;
        touch(LV_EVENT_PRESSING,5300);
        assert(starts==1 && !completed);
    }
    reset();
    touch(LV_EVENT_PRESSED,14800); /* 15 seconds since sample at time zero. */
    assert(!holding && !starts);
    reset();
    touch(LV_EVENT_PRESSED,0);
    touch(LV_EVENT_PRESSING,750);
    assert(!holding && !completed);
    return 0;
}

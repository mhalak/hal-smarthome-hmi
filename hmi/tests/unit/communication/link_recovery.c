/* Only lower-layer callbacks, clock and locking are simulated. */
#include <assert.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

typedef int esp_event_base_t;
typedef int esp_err_t;
typedef struct { int reason, rssi; } wifi_event_sta_disconnected_t;
typedef struct { int channel; } wifi_ap_record_t;
typedef struct { struct { unsigned addr; } ip; } esp_netif_ip_info_t;
enum { ESP_OK, WIFI_EVENT, IP_EVENT, WIFI_EVENT_STA_START, WIFI_EVENT_STA_CONNECTED,
       WIFI_EVENT_STA_DISCONNECTED, WIFI_EVENT_STA_STOP, IP_EVENT_STA_GOT_IP,
       IP_EVENT_STA_LOST_IP, TEST_RETRY };
#define ESP_EVENT_DEFINE_BASE(name) const int name=TEST_RETRY
#define ESP_LOGW(tag,...) ((void)0)
static uint64_t now;
static uint32_t s_wifi_generation, s_wifi_attempt;
static uint64_t s_next_rssi_ms;
static bool s_wifi_ready, s_client, locked, busy, on_ap, has_ip;
static int joins, init_calls, join_error, init_error, posts;
static int s_netif;
static bool queued, netif_down, lookup_error;
static atomic_bool s_broker_connected;
static bool s_session;
static int stops, starts, stop_error, start_error;
static atomic_bool s_radio_busy;
static uint64_t stop_ms;
static bool delayed_start, immediate_start;

static void event(int id);
static void advance(int seconds);

static int esp_wifi_stop(void)
{
    assert(!locked && !on_ap);
    ++stops;
    stop_ms = now;
    return stop_error;
}

static int esp_wifi_start(void)
{
    assert(!locked);
    ++starts;
    if (delayed_start) {
        advance(8);
        assert(!joins && !posts);
    }
    if (immediate_start) event(WIFI_EVENT_STA_START);
    return start_error;
}

#define ESP_ERR_WIFI_NOT_CONNECT 1
#define comm_mqtt_session_active(ptr) (*(ptr))
static uint64_t comm_service_now_ms(void) { return now; }
static void comm_service_lock(void) { assert(!locked); locked = true; }
static void comm_service_unlock(void) { assert(locked); locked = false; }

static void session_lost(bool wifi)
{
    assert(!locked && wifi);
    s_wifi_ready = s_session = s_broker_connected = false;
}

static bool mqtt_create(void)
{
    assert(!locked && s_wifi_ready && !s_client);
    ++init_calls;
    if (init_error) return false;
    s_client = true;
    return true;
}

static int esp_wifi_connect(void)
{
    assert(!locked);
    ++joins;
    return join_error;
}

static int esp_wifi_sta_get_ap_info(wifi_ap_record_t *ap)
{
    (void)ap;
    assert(!locked);
    return lookup_error ? 2 : (on_ap ? ESP_OK : ESP_ERR_WIFI_NOT_CONNECT);
}

static bool esp_netif_is_netif_up(int netif)
{
    (void)netif;
    return on_ap && !netif_down;
}

static int esp_netif_get_ip_info(int netif, esp_netif_ip_info_t *info)
{
    (void)netif;
    assert(!locked);
    info->ip.addr = has_ip;
    return ESP_OK;
}

static int esp_event_post(int base, int id, void *data, size_t size, int wait)
{
    assert(base == TEST_RETRY && !id && !data && !size && !wait && !locked);
    ++posts;
    if (busy) return 1;
    assert(!queued);
    queued = true;
    return ESP_OK;
}

#include "handlers.inc"

static void event(int id)
{
    wifi_event_sta_disconnected_t why = {200, -65};
    if (id == WIFI_EVENT_STA_CONNECTED) on_ap = true;
    if (id == IP_EVENT_STA_GOT_IP) on_ap = has_ip = true;
    if (id == WIFI_EVENT_STA_DISCONNECTED || id == WIFI_EVENT_STA_STOP) on_ap = has_ip = false;
    if (id == IP_EVENT_STA_LOST_IP) has_ip = false;
    const bool ip = id == IP_EVENT_STA_GOT_IP || id == IP_EVENT_STA_LOST_IP;
    wifi_event(NULL, ip ? IP_EVENT : WIFI_EVENT, id, &why);
}

static void step(void)
{
    now += 500;
    comm_mqtt_driver_tick();
    comm_mqtt_driver_tick(); /* Coalesce pending work. */
    if (queued) {
        queued = false;
        wifi_event(NULL, TEST_RETRY, 0, NULL);
    }
}

static void advance(int seconds)
{
    for (int i = 0; i < 2 * seconds; i++) step();
}

static int exercise(int test)
{
    /* Boot with a missing, failed, normal, cancelled, slow or synchronous START. */
    if (test >= 38 && test <= 43) {
        delayed_start = (test == 42);
        immediate_start = (test == 43);
        start_error = (test == 39);
        const int rc = start_initial_radio();
        if (test == 39) {
            advance(60);
            return rc != ESP_OK && !joins && !posts && !init_calls && !s_radio_busy;
        }
        if (rc != ESP_OK || (immediate_start && joins != 1)) return 0;
        if (test == 40) event(WIFI_EVENT_STA_START);
        if (test == 41) event(WIFI_EVENT_STA_STOP);
        advance(6);
        if (test == 41) return !joins && !init_calls && !posts;
        if (joins != 1) return 0;
        event(WIFI_EVENT_STA_START);
        event(IP_EVENT_STA_GOT_IP);
        advance(35);
        return joins == 1 && init_calls == 1 && s_wifi_ready && starts == 1 && !s_radio_busy;
    }
    if (test == 1) join_error = 1;
    event(WIFI_EVENT_STA_START);
    assert(joins == 1);
    switch (test) {
    case 1: /* Synchronous failure, no later DISCONNECTED event. */
        join_error = 0;
        advance(2);
        return joins == 2;
    case 2: /* Synchronous failure in the retry path. */
        event(WIFI_EVENT_STA_DISCONNECTED);
        join_error = 1;
        advance(1);
        join_error = 0;
        advance(2);
        return joins == 3;
    case 3: /* MQTT task cannot start once, address stays valid. */
        init_error = 1;
        event(IP_EVENT_STA_GOT_IP);
        init_error = 0;
        advance(4);
        return init_calls == 2 && s_client && joins == 1;
    case 4: /* Late pending retry must not run after DHCP succeeds. */
        event(WIFI_EVENT_STA_DISCONNECTED);
        event(IP_EVENT_STA_GOT_IP);
        advance(10);
        return joins == 1 && init_calls == 1;
    case 5: /* Explicit stop disarms pending work. */
        event(WIFI_EVENT_STA_DISCONNECTED);
        event(WIFI_EVENT_STA_STOP);
        advance(90);
        return joins == 1 && !s_wifi_ready;
    case 6: /* Temporary scheduling failure. */
        busy = true;
        event(WIFI_EVENT_STA_DISCONNECTED);
        advance(2);
        busy = false;
        advance(2);
        return joins == 2;
    case 7: /* No completion event and no AP. */
        advance(65);
        return joins >= 2 && joins <= 4;
    case 8: /* Association and address, but GOT_IP event never delivered. */
        event(WIFI_EVENT_STA_CONNECTED);
        has_ip = true;
        advance(65);
        return joins == 1 && s_client && s_wifi_ready;
    case 9: /* Healthy station even when the broker itself is unavailable. */
        event(WIFI_EVENT_STA_CONNECTED);
        event(IP_EVENT_STA_GOT_IP);
        advance(600);
        return joins == 1 && init_calls == 1 && posts == 0;
    case 10: /* Backoff, cap, reset and reuse of the existing MQTT client. */
        for (int i = 0; i < 8; i++) {
            int delay = i < 5 ? 1 << i : 30;
            event(WIFI_EVENT_STA_DISCONNECTED);
            advance(delay - 1);
            if (joins != i + 1) return 0;
            advance(1);
            if (joins != i + 2) return 0;
        }
        event(IP_EVENT_STA_GOT_IP);
        event(WIFI_EVENT_STA_DISCONNECTED);
        advance(1);
        event(IP_EVENT_STA_GOT_IP);
        return joins == 10 && init_calls == 1 && s_wifi_ready;
    case 11: /* Unavailable DHCP must not cause repeated radio resets. */
        event(WIFI_EVENT_STA_CONNECTED);
        advance(120);
        if (joins != 1 || init_calls) return 0;
        event(IP_EVENT_STA_GOT_IP);
        return init_calls == 1;
    case 12: /* Failure to create MQTT followed by a real disconnect. */
        init_error = 1;
        event(IP_EVENT_STA_GOT_IP);
        event(WIFI_EVENT_STA_DISCONNECTED);
        init_error = 0;
        advance(5);
        if (init_calls != 1 || joins != 2) return 0;
        event(IP_EVENT_STA_GOT_IP);
        return init_calls == 2 && s_client;
    case 13: /* Delayed LOST_IP during backoff cannot cancel the next join. */
        event(WIFI_EVENT_STA_DISCONNECTED);
        event(IP_EVENT_STA_LOST_IP);
        advance(1);
        return joins == 2;
    case 14: /* Synthetic IP loss without a Wi-Fi disconnect. */
        event(IP_EVENT_STA_GOT_IP);
        event(IP_EVENT_STA_LOST_IP);
        advance(20);
        if (joins != 1 || s_wifi_ready) return 0;
        has_ip = true;
        advance(65);
        return s_wifi_ready && joins == 1 && init_calls == 1;
    case 15: /* An event already queued must re-check the live deadline. */
        event(WIFI_EVENT_STA_DISCONNECTED);
        now += 1000;
        comm_mqtt_driver_tick();
        if (!queued) return 0;
        event(IP_EVENT_STA_GOT_IP);
        queued = false;
        wifi_event(NULL, TEST_RETRY, 0, NULL);
        advance(90);
        return joins == 1 && init_calls == 1 && posts == 1;
    case 16: /* Do not treat cached IP from a down netif as a recovery. */
        event(WIFI_EVENT_STA_CONNECTED);
        has_ip = true;
        netif_down = true;
        advance(35);
        if (init_calls || s_wifi_ready) return 0;
        netif_down = false;
        advance(6);
        return init_calls == 1 && s_wifi_ready && joins == 1;
    case 17: /* The low word of the clock wraps at the deadline. */
        now = UINT32_MAX - 999u;
        event(WIFI_EVENT_STA_DISCONNECTED);
        step();
        if (joins != 1) return 0;
        advance(1);
        return joins == 2;
    case 18: /* Sustained create failures back off without recycling Wi-Fi. */
        init_error = 1;
        event(IP_EVENT_STA_GOT_IP);
        advance(62);
        if (init_calls != 7 || joins != 1) return 0;
        init_error = 0;
        advance(30);
        return init_calls == 8 && s_client && joins == 1;
    case 19: /* An old IP notification arrives after the station was stopped. */
        event(WIFI_EVENT_STA_STOP);
        event(IP_EVENT_STA_GOT_IP);
        event(WIFI_EVENT_STA_DISCONNECTED);
        advance(60);
        return !s_wifi_ready && !init_calls && joins == 1;
    case 20: /* MQTT reconnected before the delayed IP event. */
        event(IP_EVENT_STA_GOT_IP);
        event(WIFI_EVENT_STA_DISCONNECTED);
        advance(1);
        event(WIFI_EVENT_STA_CONNECTED);
        s_session = true;
        event(IP_EVENT_STA_GOT_IP);
        if (!s_broker_connected || init_calls != 1) return 0;
        event(WIFI_EVENT_STA_DISCONNECTED);
        event(IP_EVENT_STA_GOT_IP);
        return !s_broker_connected && init_calls == 1;
    case 21: /* A query failure is not proof of disassociation. */
        event(WIFI_EVENT_STA_CONNECTED);
        lookup_error = true;
        advance(32);
        if (joins != 1) return 0;
        lookup_error = false;
        has_ip = true;
        advance(10);
        return s_wifi_ready && joins == 1;
    case 22: /* A continuous outage, including repeated failed associations. */
        event(IP_EVENT_STA_GOT_IP);
        event(WIFI_EVENT_STA_DISCONNECTED);
        for (int i = 0; i < 5; i++) {
            advance(3);
            event(WIFI_EVENT_STA_DISCONNECTED);
        }
        advance(164);
        assert(!stops);
        for (int i = 0; i < 64 && !stops; i++) step();
        assert(stops == 1 && s_radio_busy && stop_ms == now);
        event(WIFI_EVENT_STA_STOP);
        advance(1);
        event(WIFI_EVENT_STA_START);
        assert(!s_radio_busy && starts == 1);
        event(IP_EVENT_STA_GOT_IP);
        advance(1800);
        return stops == 1 && init_calls == 1 && s_wifi_ready;
    case 23: /* An associated station waiting for DHCP must not be cycled. */
        event(WIFI_EVENT_STA_CONNECTED);
        advance(2000);
        return !stops && joins == 1;
    case 24: /* Recheck the radio after a queued timeout and keep a late join. */
        advance(179);
        step();
        now += 500;
        comm_mqtt_driver_tick();
        assert(queued);
        on_ap = has_ip = true;
        queued = false;
        wifi_event(NULL, TEST_RETRY, 0, NULL);
        return !stops && s_wifi_ready;
    case 25: /* A manual scan holds the same radio reservation. */
        s_radio_busy = true;
        advance(210);
        assert(!stops);
        s_radio_busy = false;
        advance(6);
        return stops == 1;
    case 26: /* Failed stop must not inhibit reconnect, or spin. */
        stop_error = 1;
        advance(180);
        int attempted = joins;
        assert(stop_ms == 180000);
        advance(800);
        return stops == 1 && !s_radio_busy && joins > attempted && !starts;
    case 27: /* STOP/START in order, failed start with retry, stale GOT_IP. */
        advance(180);
        event(WIFI_EVENT_STA_STOP);
        start_error = 1;
        advance(2);
        event(IP_EVENT_STA_GOT_IP);
        assert(!s_wifi_ready && !init_calls && starts == 1);
        start_error = 0;
        advance(30);
        event(WIFI_EVENT_STA_START);
        event(IP_EVENT_STA_GOT_IP);
        return !s_radio_busy && s_wifi_ready && init_calls == 1 && starts >= 2;
    case 28: /* 15 minute spacing survives a brief successful association. */
        advance(180);
        event(WIFI_EVENT_STA_STOP);
        advance(1);
        event(WIFI_EVENT_STA_START);
        event(IP_EVENT_STA_GOT_IP);
        event(WIFI_EVENT_STA_DISCONNECTED);
        advance(898);
        assert(stops == 1);
        advance(31);
        return stops == 2;
    case 29: /* Probe errors and an explicit STOP never justify a cycle. */
        lookup_error = true;
        advance(240);
        event(WIFI_EVENT_STA_STOP);
        lookup_error = false;
        advance(600);
        return stops == 0 && !starts;
    case 30: /* Delayed retry after a long, healthy session starts a new outage. */
        event(IP_EVENT_STA_GOT_IP);
        advance(600);
        event(WIFI_EVENT_STA_DISCONNECTED);
        advance(179);
        assert(!stops);
        advance(32);
        return stops == 1;
    case 31: /* A missing stop notification must not strand the radio. */
        advance(185);
        assert(stops == 1 && starts == 1);
        event(WIFI_EVENT_STA_START);
        event(IP_EVENT_STA_GOT_IP);
        return s_wifi_ready && !s_radio_busy;
    case 32: /* An old IP event cannot cancel a retry after disassociation. */
        event(WIFI_EVENT_STA_DISCONNECTED);
        has_ip = true;
        wifi_event(NULL, IP_EVENT, IP_EVENT_STA_GOT_IP, NULL);
        advance(2);
        return !s_wifi_ready && !init_calls && joins == 2;
    case 33: /* A cached address on a down interface is not usable. */
        event(WIFI_EVENT_STA_CONNECTED);
        netif_down = true;
        event(IP_EVENT_STA_GOT_IP);
        if (s_wifi_ready || init_calls) return 0;
        netif_down = false;
        advance(31);
        return s_wifi_ready && init_calls == 1 && joins == 1;
    case 34: /* A delayed loss from a preceding lease must not end the new session. */
        event(IP_EVENT_STA_GOT_IP);
        s_session = true;
        s_broker_connected = true;
        wifi_event(NULL, IP_EVENT, IP_EVENT_STA_LOST_IP, NULL);
        advance(60);
        return s_wifi_ready && s_session && s_broker_connected && !posts && joins == 1;
    case 35: { /* START delivered after the restart timeout cannot cause two joins. */
        advance(189);
        if (starts != 1 || s_radio_busy || !s_station_started) return 0;
        const int before = joins;
        event(WIFI_EVENT_STA_START);
        event(IP_EVENT_STA_GOT_IP);
        advance(200);
        return joins == before && s_wifi_ready && init_calls == 1;
    }
    case 36: /* A pending manual scan remains reserved when an IP arrives. */
        s_radio_busy = true;
        advance(200);
        event(IP_EVENT_STA_GOT_IP);
        advance(60);
        if (!s_radio_busy || !s_wifi_ready || stops || joins != 1) return 0;
        s_radio_busy = false;
        advance(1);
        return !stops && joins == 1;
    case 37: /* A late STOP during the start wait does not cancel its fallback. */
        advance(183);
        event(WIFI_EVENT_STA_STOP);
        advance(6);
        event(IP_EVENT_STA_GOT_IP);
        return starts == 1 && !s_radio_busy && s_wifi_ready;
    case 44: /* IP silently expired while client creation was backed off. */
    case 45: /* The AP disappeared without a disconnect notification. */
    case 46: /* A transient AP lookup error does not justify a new join. */
        init_error = 1;
        event(IP_EVENT_STA_GOT_IP);
        init_error = 0;
        if (test == 44) has_ip = false;
        if (test == 45) on_ap = has_ip = false;
        if (test == 46) lookup_error = true;
        advance(2);
        if (init_calls != 1 || s_client || stops) return 0;
        if (test != 46 && s_wifi_ready) return 0;
        if (joins != (test == 45 ? 2 : 1)) return 0;
        lookup_error = false;
        on_ap = has_ip = true;
        advance(31);
        return init_calls == 2 && s_client && s_wifi_ready && !stops;
    default: return 0;
    }
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    const int test = atoi(argv[1]);
    const int passed = exercise(test);
    printf("case %2d: %s joins=%d clients=%d posts=%d\n", test, passed ? "PASS" : "FAIL",
           joins, init_calls, posts);
    return !passed;
}

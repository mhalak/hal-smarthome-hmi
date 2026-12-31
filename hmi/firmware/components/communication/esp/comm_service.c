#include "comm_service.h"

#include <string.h>

#include "driver/uart.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "communication_adapter_c.h"
#include "communication_gmr.h"
#include "communication_rtu_framer.h"
#include "communication_settings.h"
#include "communication_uart.h"
#include "comm_service_internal.h"

#ifdef CONFIG_HMI_COMM_ENABLE
#define COMM_COMPILED_IN true
#else
#define COMM_COMPILED_IN false
#endif

#define NVS_NAMESPACE "comm"

#ifdef CONFIG_ESP_CONSOLE_UART_NUM
#define COMM_CONSOLE_UART CONFIG_ESP_CONSOLE_UART_NUM
#else
#define COMM_CONSOLE_UART (-1)
#endif

static const char *TAG = "comm";
static SemaphoreHandle_t s_lock;
static comm_settings_t s_settings;
static volatile bool s_running;
static QueueHandle_t s_uart_events;
static esp_timer_handle_t s_tick;
static comm_manifest_owner_t s_owner;
static uint64_t s_owner_revision;
static bool s_manifest_prepared;

/* One monotonic 64-bit millisecond clock for the whole communication layer and the registry. */
static uint64_t now_ms(void) { return (uint64_t)(esp_timer_get_time() / 1000); }

/* Source loss and TTL expiry must become visible in the registry without anybody polling the
 * adapter (the GUI reads the registry directly), so a periodic tick applies them. */
#define COMM_TICK_PERIOD_US (500 * 1000)
static void tick_cb(void *arg)
{
    (void)arg;
    if(s_settings.config.transport==COMM_TRANSPORT_MQTT)comm_mqtt_driver_tick();
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) != pdTRUE) return;   /* busy: the next tick follows */
    comm_adapter_tick(now_ms());
    xSemaphoreGive(s_lock);
}

void comm_service_lock(void) { xSemaphoreTake(s_lock, portMAX_DELAY); }
/* A Water frame or the periodic adapter tick can briefly own the lock.
 * Bound this wait to a few milliseconds. Network I/O is outside this lock. */
bool comm_service_try_valve_lock(void)
{
    return s_lock && xSemaphoreTake(s_lock,pdMS_TO_TICKS(5))==pdTRUE;
}
void comm_service_unlock(void) { xSemaphoreGive(s_lock); }
uint64_t comm_service_now_ms(void) { return now_ms(); }

static comm_kv_result_t nvs_get(void *ctx, const char *key, char *out, size_t cap)
{
    nvs_handle_t handle = *(nvs_handle_t *)ctx;
    size_t length = cap;
    const esp_err_t err = nvs_get_str(handle, key, out, &length);
    if (err == ESP_OK) return COMM_KV_OK;
    return err == ESP_ERR_NVS_NOT_FOUND ? COMM_KV_ABSENT : COMM_KV_ERROR;
}

#if !defined(CONFIG_HMI_LIVE_TELEMETRY_ONLY) && !defined(CONFIG_HMI_GATEWAY_VALVE)
static comm_kv_result_t nothing_stored(void *ctx, const char *key, char *out, size_t cap)
{
    (void)ctx; (void)key; (void)out; (void)cap;
    return COMM_KV_ABSENT;
}
#endif

static comm_error_t load_settings(void)
{
    /* Live commissioning owns a separate provisioning partition. Never fall
     * back to the legacy namespace or erase either partition on failure. */
    nvs_handle_t handle;
#if defined(CONFIG_HMI_LIVE_TELEMETRY_ONLY) || defined(CONFIG_HMI_GATEWAY_VALVE)
    if (nvs_flash_init_partition("comm_cfg") != ESP_OK) return COMM_ERR_DRIVER;
    const esp_err_t err = nvs_open_from_partition("comm_cfg", NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err == ESP_ERR_NVS_NOT_FOUND) return COMM_ERR_SETTING;
#else
    if (nvs_flash_init() != ESP_OK) return COMM_ERR_DRIVER;
    const esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err == ESP_ERR_NVS_NOT_FOUND) return comm_settings_load(&s_settings, nothing_stored, NULL);
#endif
    if (err != ESP_OK) return COMM_ERR_DRIVER;
#if defined(CONFIG_HMI_LIVE_TELEMETRY_ONLY) || defined(CONFIG_HMI_GATEWAY_VALVE)
    const comm_error_t result = comm_settings_load_live_mqtt(&s_settings, nvs_get, &handle);
#else
    const comm_error_t result = comm_settings_load(&s_settings, nvs_get, &handle);
#endif
    nvs_close(handle);
    return result;
}

comm_error_t comm_service_prepare_manifest(const comm_manifest_owner_t *owner)
{
#if defined(CONFIG_HMI_MANIFEST_TEST_MODE) && defined(CONFIG_HMI_COMM_ENABLE)
    if (s_running || s_manifest_prepared || !owner || !owner->boot || !owner->apply)
        return COMM_ERR_SETTING;
    comm_error_t err = load_settings();
    if (err != COMM_OK) return err;
    const bool rtu = s_settings.config.transport == COMM_TRANSPORT_MODBUS_RTU;
    if (rtu ? s_settings.rtu_mailbox_base < 0 : !s_settings.named_prefix[0]) return COMM_ERR_SETTING;
    gmr_t *registry = gmr_global();
    gmr_versions_t v;
    if (!registry || gmr_versions(registry, &v) != GMR_OK) return COMM_ERR_GMR;
    comm_span_t spans[3] = {0};
    size_t count = 0;
    if (rtu) {
        err = comm_rtu_reserved_spans_v2(&s_settings.mapping, s_settings.rtu_directory_base,
            (uint32_t)v.capacity, s_settings.rtu_mailbox_base, spans, 3, &count);
        if (err != COMM_OK) return err;
    }
    uint64_t revision = 0;
    if (!owner->boot(owner->context, registry, s_settings.mapping.signal_count, spans, count, &revision))
        return COMM_ERR_GMR;
    s_owner = *owner;
    s_owner_revision = revision;
    s_manifest_prepared = true;
    return COMM_OK;
#else
    (void)owner;
    return COMM_ERR_DISABLED;
#endif
}

bool comm_service_manifest_enabled(void) { return s_manifest_prepared; }

bool comm_service_manifest_apply_pending(comm_mqtt_reply_t *reply)
{
    if (!s_manifest_prepared) return false;
    comm_manifest_job_t job;
    comm_service_lock();
    const bool claimed = comm_adapter_claim_manifest(now_ms(), &job);
    comm_service_unlock();
    if (!claimed) return false;
    const int result = s_owner.apply(s_owner.context, job.revision, job.data, job.length);
    comm_service_lock();
    const bool finished = comm_adapter_finish_manifest(now_ms(), &job, result);
    const bool ready = finished && reply && comm_adapter_take_mqtt_reply(reply);
    comm_service_unlock();
    return ready;
}

/* One received frame goes through the adapter; the response (if any) is written back. */
static void handle_frame(uart_port_t port, const uint8_t *frame, size_t length)
{
    uint8_t response[256];             /* a mapped read answers up to 5 + 2 * 64 bytes */
    xSemaphoreTake(s_lock, portMAX_DELAY);
    const size_t out = comm_adapter_on_rtu_frame(now_ms(), frame, length, response, sizeof response);
    xSemaphoreGive(s_lock);
    if (out > 0) {
        uart_write_bytes(port, response, out);
        uart_wait_tx_done(port, pdMS_TO_TICKS(100));
    }
    (void)comm_service_manifest_apply_pending(NULL);
}

/* Frame boundaries come from the UART peripheral's RX-timeout event (line idle), not from
 * task timing. Line errors and overflows poison the frame in progress; the receiver then
 * resynchronises at the next boundary. */
static void rtu_task(void *arg)
{
    (void)arg;
    const uart_port_t port = (uart_port_t)CONFIG_HMI_COMM_UART_PORT;
    static comm_rtu_framer_t framer;
    comm_rtu_framer_init(&framer);
    uint8_t chunk[128];
    uart_event_t event;
    for (;;) {
        if (xQueueReceive(s_uart_events, &event, portMAX_DELAY) != pdTRUE) continue;
        switch (event.type) {
        case UART_DATA: {
            size_t left = event.size;
            while (left > 0) {
                const size_t want = left < sizeof chunk ? left : sizeof chunk;
                const int got = uart_read_bytes(port, chunk, (uint32_t)want, 0);
                if (got <= 0) break;
                comm_rtu_framer_push(&framer, chunk, (size_t)got);
                left -= (size_t)got;
            }
            if (event.timeout_flag) {
                const uint8_t *frame;
                size_t length;
                if (comm_rtu_framer_boundary(&framer, &frame, &length)) handle_frame(port, frame, length);
            }
            break;
        }
        case UART_PARITY_ERR:
        case UART_FRAME_ERR:
        case UART_BREAK:
            comm_rtu_framer_mark_bad(&framer);
            break;
        case UART_FIFO_OVF:
        case UART_BUFFER_FULL:
            uart_flush_input(port);
            xQueueReset(s_uart_events);
            comm_rtu_framer_mark_bad(&framer);
            break;
        default:
            break;
        }
    }
}

static bool uart_is_installed_op(void *ctx, int port)
{
    (void)ctx;
    return uart_is_driver_installed((uart_port_t)port);
}

static bool uart_install_op(void *ctx, int port)
{
    (void)ctx;
    return uart_driver_install((uart_port_t)port, 512, 0, 20, &s_uart_events, 0) == ESP_OK;
}

static bool uart_configure_op(void *ctx, const comm_uart_params_t *p)
{
    (void)ctx;
    const uart_port_t port = (uart_port_t)p->port;
    uart_config_t uart = {
        .baud_rate = (int)p->baud,
        .data_bits = UART_DATA_8_BITS,
        .parity = p->parity == COMM_PARITY_EVEN ? UART_PARITY_EVEN
                  : p->parity == COMM_PARITY_ODD ? UART_PARITY_ODD : UART_PARITY_DISABLE,
        /* Modbus RTU uses 11-bit characters: two stop bits without parity. */
        .stop_bits = p->parity == COMM_PARITY_NONE ? UART_STOP_BITS_2 : UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    return uart_param_config(port, &uart) == ESP_OK &&
           uart_set_pin(port, p->tx, p->rx, p->de, UART_PIN_NO_CHANGE) == ESP_OK &&
           uart_set_mode(port, UART_MODE_RS485_HALF_DUPLEX) == ESP_OK &&
           uart_set_rx_timeout(port, COMM_RTU_RX_TIMEOUT_SYMBOLS) == ESP_OK;
}

static void uart_remove_op(void *ctx, int port)
{
    (void)ctx;
    uart_driver_delete((uart_port_t)port);
}

static comm_uart_params_t rtu_pins(void)
{
    return (comm_uart_params_t){
        .port = CONFIG_HMI_COMM_UART_PORT,
        .tx = CONFIG_HMI_COMM_UART_TX,
        .rx = CONFIG_HMI_COMM_UART_RX,
        .de = CONFIG_HMI_COMM_UART_DE,
    };
}

bool comm_service_rtu_pins_ready(const int *reserved,size_t count)
{
    const comm_uart_params_t pins=rtu_pins();
    return comm_uart_validate_pins(&pins,reserved,count,COMM_CONSOLE_UART)==COMM_OK;
}

static comm_error_t start_rtu(const int *reserved, size_t reserved_count)
{
    comm_uart_params_t params=rtu_pins();
    params.baud=s_settings.rtu_baud;
    params.parity=s_settings.rtu_parity;
    const comm_uart_ops_t ops = {NULL, uart_is_installed_op, uart_install_op, uart_configure_op, uart_remove_op};
    /* Validates pins and ownership before the first driver call; deletes only what it installed. */
    comm_error_t err = comm_uart_open(&ops, &params, reserved, reserved_count, COMM_CONSOLE_UART);
    if (err != COMM_OK) {
        ESP_LOGW(TAG, "RS485 UART not opened: %s", comm_error_name(err));
        return err;
    }
    if (xTaskCreate(rtu_task, "comm_rtu", s_manifest_prepared ? 12288 : 6144, NULL, 5, NULL) != pdPASS) {
        uart_remove_op(NULL, params.port);
        return COMM_ERR_DRIVER;
    }
    return COMM_OK;
}

/* Marks everything the adapter wrote stale in the registry and stops it (under the lock, so a
 * tick or frame in flight finishes first). */
static void stop_adapter(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (!comm_adapter_stop(now_ms())) ESP_LOGW(TAG, "some registry entities could not be marked stale");
    xSemaphoreGive(s_lock);
}

static comm_error_t start_service(const int *reserved_gpios,size_t reserved_count,
    comm_kv_get_fn source,void *context)
{
    if (!COMM_COMPILED_IN) return COMM_ERR_DISABLED;
    if (s_running) return COMM_OK;
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    if (!s_lock) return COMM_ERR_DRIVER;

#ifdef CONFIG_HMI_MANIFEST_TEST_MODE
    if (!s_manifest_prepared) return COMM_ERR_SETTING;
#endif
    comm_error_t err;
#if defined(CONFIG_HMI_LIVE_TELEMETRY_ONLY) || defined(CONFIG_HMI_GATEWAY_VALVE)
    err = source ? comm_settings_load_live(&s_settings,source,context) : load_settings();
#else
    err = s_manifest_prepared ? COMM_OK :
        source ? comm_settings_load(&s_settings,source,context) : load_settings();
#endif
    if (err != COMM_OK) {
        ESP_LOGW(TAG, "not started: %s", comm_error_name(err));
        return err;
    }
    /* The registry owns the values. The same bootstrap the Energy dashboard uses registers the
     * entities (idempotent), so neither side depends on who starts first. */
    gmr_t *registry = gmr_global();
    if (!registry) return COMM_ERR_DRIVER;
    if (comm_gmr_bootstrap_energy(registry) != GMR_OK) {
        ESP_LOGW(TAG, "not started: %s", comm_error_name(COMM_ERR_GMR));
        return COMM_ERR_GMR;
    }
    s_settings.config.registry = registry;
    if (!s_tick) {                                   /* created before any driver starts, started last */
        const esp_timer_create_args_t args = {.callback = tick_cb, .name = "comm_tick"};
        if (esp_timer_create(&args, &s_tick) != ESP_OK) {
            s_tick = NULL;
            return COMM_ERR_DRIVER;
        }
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    err = comm_adapter_set_named_mqtt_prefix(s_settings.named_prefix);
    if (err == COMM_OK) err = comm_adapter_set_rtu_directory_base(s_settings.rtu_directory_base);
    if (err == COMM_OK) err = comm_adapter_set_rtu_manifest_mailbox_base(s_settings.rtu_mailbox_base);
    if (err == COMM_OK && s_manifest_prepared) {
        if (!comm_adapter_set_manifest_active_revision(s_owner_revision)) err = COMM_ERR_SETTING;
        else err = comm_adapter_set_manifest_test_mode(true);
    }
    if (err == COMM_OK) {
#if defined(CONFIG_HMI_LIVE_TELEMETRY_ONLY) || defined(CONFIG_HMI_GATEWAY_VALVE)
        err = s_settings.config.transport == COMM_TRANSPORT_MODBUS_RTU ?
            comm_adapter_start_live_rtu(&s_settings.config, now_ms()) :
            comm_adapter_start_live_mqtt(&s_settings.config, now_ms());
#else
        err = comm_adapter_start(&s_settings.config, now_ms());
#endif
    }
    xSemaphoreGive(s_lock);
    if (err != COMM_OK) {
        ESP_LOGW(TAG, "not started: %s", comm_error_name(err));
        return err;
    }
    /* The expiry tick runs before any driver can deliver data, so values can never be left fresh
     * without one. If it cannot start, nothing has been started that needs it. */
    if (esp_timer_start_periodic(s_tick, COMM_TICK_PERIOD_US) != ESP_OK) {
        ESP_LOGW(TAG, "expiry tick could not be started");   /* fail closed: no tick, no service */
        stop_adapter();
        return COMM_ERR_DRIVER;
    }
    if (s_settings.config.transport == COMM_TRANSPORT_MODBUS_RTU) {
        err = start_rtu(reserved_gpios, reserved_count);
    } else {
        err = comm_mqtt_driver_start(&s_settings);
        if (err != COMM_OK) ESP_LOGW(TAG, "MQTT driver not started: %s", comm_error_name(err));
    }
    if (err != COMM_OK) {                            /* the drivers clean up after themselves on failure */
        esp_timer_stop(s_tick);
        stop_adapter();
        return err;
    }
    s_running = true;
    ESP_LOGI(TAG, "running (%s)", s_settings.config.transport == COMM_TRANSPORT_MQTT ? "mqtt" : "modbus_rtu");
    return COMM_OK;
}

bool comm_service_running(void) { return s_running; }

void comm_service_snapshot(comm_live_data_t *out)
{
    if (!out) return;
    if (!s_running) {
        memset(out, 0, sizeof *out);
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    comm_adapter_snapshot(now_ms(), out);
    xSemaphoreGive(s_lock);
}

void comm_service_diagnostics(comm_diagnostics_t *out)
{
    if (!out) return;
    if (!s_running) {
        memset(out, 0, sizeof *out);
        return;
    }
    /* Sample the radio outside the adapter lock, then snapshot its channel
     * and link events under the same lock as the session counters. */
    if(s_settings.config.transport==COMM_TRANSPORT_MQTT)(void)comm_mqtt_driver_rssi();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    comm_adapter_diagnostics(now_ms(), out);
    if (s_settings.config.transport == COMM_TRANSPORT_MQTT) {
        comm_mqtt_session_stats_t st;
        comm_mqtt_driver_stats(&st);
        out->wifi_ready = comm_mqtt_driver_wifi_ready();
        comm_mqtt_driver_link_stats(out);
        out->mqtt_sessions = st.sessions;
        out->mqtt_oversized = st.oversized;
        out->mqtt_malformed_fragments = st.malformed;
        out->mqtt_aborted_messages = st.aborted;
        out->mqtt_subscribe_failed = st.subscribe_failed;
    }
    xSemaphoreGive(s_lock);
}


comm_error_t comm_service_start(const int *reserved_gpios,size_t reserved_count)
{
    return start_service(reserved_gpios,reserved_count,NULL,NULL);
}
comm_error_t comm_service_start_with_source(const int *reserved_gpios,size_t reserved_count,
    comm_kv_get_fn source,void *context)
{
#if CONFIG_HMI_LIVE_TELEMETRY_ONLY || CONFIG_HMI_GATEWAY_VALVE
    if(!source)return COMM_ERR_SETTING;
    return start_service(reserved_gpios,reserved_count,source,context);
#else
    (void)reserved_gpios;(void)reserved_count;(void)source;(void)context;
    return COMM_ERR_DISABLED;
#endif
}

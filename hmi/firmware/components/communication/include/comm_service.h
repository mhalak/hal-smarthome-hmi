#ifndef SMARTHOME_COMM_SERVICE_H
#define SMARTHOME_COMM_SERVICE_H

/* ESP-IDF service around the CommunicationAdapter: loads settings from NVS, starts the
 * one configured transport driver and exposes the canonical data. Compiled into every
 * firmware build, but it does nothing unless CONFIG_HMI_COMM_ENABLE is set AND the
 * installation is assigned in storage. It does not issue equipment commands. */
#include <stddef.h>

#include "communication_types.h"
#include "communication_settings.h"

#ifdef __cplusplus
extern "C" {
#endif

/* COMM_OK when running; COMM_ERR_DISABLED when not enabled in the build; otherwise the
 * reason it stayed off (e.g. COMM_ERR_UNASSIGNED_RTU). Never fatal to the caller.
 * reserved_gpios lists the pins the application already uses (display, touch, I2C, ...); the
 * RS485 pins must not be any of them. */
comm_error_t comm_service_start(const int *reserved_gpios, size_t reserved_count);
/* Live-only composition entry point. Source is consumed synchronously and
 * validated before any network activity. A rejected source never falls back. */
comm_error_t comm_service_start_with_source(const int *reserved_gpios,size_t reserved_count,
    comm_kv_get_fn source,void *context);
/* Before graphics or ingress: boot the durable owner using the same stored
 * settings and all RTU spans. Only the isolated test build can prepare it. */
typedef struct {
    void *context;
    bool (*boot)(void *, gmr_t *, uint16_t static_handles, const comm_span_t *, size_t, uint64_t *revision);
    int (*apply)(void *, uint64_t revision, const uint8_t *, size_t);
} comm_manifest_owner_t;
comm_error_t comm_service_prepare_manifest(const comm_manifest_owner_t *owner);
bool comm_service_running(void);
/* Live firmware: asynchronous station scan. Poll with start=false for the result.
 * -2 indicates running, -1 failure, and nonnegative values are SSID counts. */
bool comm_service_wifi_connected(void);
bool comm_service_mqtt_broker_connected(void);
/* Single GUI producer, zero wait. Only dedicated button events are accepted. */
bool comm_service_water_button(uint32_t elapsed_ms,int64_t utc_ms);
int comm_service_wifi_scan(bool start, char (*ssids)[33], size_t capacity);
/* Thread safe. Without a running service every signal is missing. */
void comm_service_snapshot(comm_live_data_t *out);
void comm_service_diagnostics(comm_diagnostics_t *out);

#ifdef __cplusplus
}
#endif
#endif

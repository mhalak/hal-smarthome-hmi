#ifndef SMARTHOME_COMM_SERVICE_INTERNAL_H
#define SMARTHOME_COMM_SERVICE_INTERNAL_H

/* Shared between the service and its transport drivers. Not part of the public interface. */
#include <stdint.h>

#include "communication_mqtt_session.h"
#include "communication_settings.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The adapter is not thread safe: every call into it goes through this lock. */
void comm_service_lock(void);
bool comm_service_try_lock(void);
bool comm_service_try_valve_lock(void);
void comm_service_unlock(void);
uint64_t comm_service_now_ms(void);
bool comm_service_manifest_enabled(void);
/* Called only by the selected ingress task, after the immediate response.
 * Applies outside the lock; MQTT takes the final reply in the same task. */
bool comm_service_manifest_apply_pending(comm_mqtt_reply_t *reply);

/* MQTT driver (esp/comm_mqtt_driver.c). Starts Wi-Fi and the broker client for the settings
 * loaded from storage; the settings must stay valid. Returns COMM_OK when started; the
 * connection itself is established in the background. */
comm_error_t comm_mqtt_driver_start(const comm_settings_t *settings);
/* Called by the communication timer outside the adapter lock. */
void comm_mqtt_driver_tick(void);
/* Session counters, taken under comm_service_lock(). */
void comm_mqtt_driver_stats(comm_mqtt_session_stats_t *out);
void comm_mqtt_driver_link_stats(comm_diagnostics_t *out);
bool comm_mqtt_driver_wifi_ready(void); /* under comm_service_lock() */
int32_t comm_mqtt_driver_rssi(void); /* diagnostics reader, outside comm_service_lock() */

#ifdef __cplusplus
}
#endif
#endif

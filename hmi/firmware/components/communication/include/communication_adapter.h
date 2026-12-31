#ifndef SMARTHOME_COMMUNICATION_ADAPTER_H
#define SMARTHOME_COMMUNICATION_ADAPTER_H

#include <stddef.h>
#include <stdint.h>

#include "communication_manifest_handoff.h"
#include "communication_types.h"

namespace smarthome {

/* The single public entry point of the communication layer.
 *
 * Exactly one transport is active, chosen by comm_config_t at start(). Drivers feed
 * raw input through the on_* methods; input for the inactive transport is rejected and
 * counted, and the inactive transport is never initialized. The adapter reads no clock:
 * every call carries one monotonic 64-bit millisecond clock (the registry's receive clock). Not thread safe; the owner
 * serialises calls (one task, or one lock).
 */
class CommunicationAdapter {
public:
    CommunicationAdapter();
    ~CommunicationAdapter();
    CommunicationAdapter(const CommunicationAdapter &) = delete;
    CommunicationAdapter &operator=(const CommunicationAdapter &) = delete;

    /* Validates the configuration and mapping, then initializes only the selected
     * transport. On error nothing is started. */
    comm_error_t start(const comm_config_t &config, uint64_t now_ms, bool live_mqtt = false);
    /* Fixed telemetry banks only. No mapped operations or management windows. */
    comm_error_t start_live_rtu(const comm_config_t &config, uint64_t now_ms);
    /* Marks everything this adapter wrote stale in the registry (at now_ms), then stops. False
     * if some entity could not be invalidated. */
    bool stop(uint64_t now_ms);
    bool running() const;

    /* Applies heartbeat expiry at now_ms. The owner calls this periodically so that loss of
     * the source becomes visible in the registry without anybody reading the adapter. */
    void tick(uint64_t now_ms);
    /* Like tick(), returning whether the source is alive without reading a signal snapshot. */
    bool source_alive(uint64_t now_ms);

    /* Compatibility view of the three-signal legacy map, derived from the registry (the
     * registry owns the values; the adapter keeps none). Evaluates freshness at now_ms. */
    void snapshot(uint64_t now_ms, comm_live_data_t *out);
    comm_diagnostics_t diagnostics(uint64_t now_ms) const;

    /* Optional, before start(): enables the MQTT named operations (#70) under this topic prefix.
     * Empty or null keeps them off (the default). An invalid prefix is COMM_ERR_SETTING and
     * leaves the previous choice. Only meaningful for the MQTT transport. */
    comm_error_t set_named_mqtt_prefix(const char *prefix);
    /* Optional, before start(): opens the read-only registry directory window (#71) of the Modbus RTU
     * transport at this base address. -1 (the default) keeps it off; 0..65535 enables it; anything else
     * is COMM_ERR_SETTING and leaves the previous choice. start() refuses a window that overlaps the
     * legacy bank or a mapped value, or runs past 0xFFFF (COMM_ERR_LAYOUT). Ignored by the MQTT transport. */
    comm_error_t set_rtu_directory_base(int32_t base);
    /* Optional, before start(): opens the 83-register manifest mailbox (#22) of the Modbus RTU transport at this base
     * address, the RTU counterpart of the MQTT management topics. -1 (the default) keeps it off; 0..65535 is accepted
     * as a number and start() refuses (COMM_ERR_LAYOUT) a span that overlaps the legacy bank, the directory window or a
     * mapped value, or runs past 0xFFFF. It is claimed only when an authority is installed (set_manifest_authority):
     * default deny. Ignored by the MQTT transport. */
    comm_error_t set_rtu_manifest_mailbox_base(int32_t base);
    /* Optional, before start(): installs the injected authority of staged manifest delivery (#71, see
     * communication_manifest_handoff.h). Null clears it (the default: disabled, the management topics are not claimed).
     * An incomplete authority or a running adapter is COMM_ERR_SETTING. start() then requires a management ingress
     * (COMM_ERR_SETTING otherwise): the MQTT transport with a named prefix, where requests arrive on
     * <prefix>/_mgmt/manifest/{begin,chunk,commit,abort} and replies leave on <prefix>/_mgmt/manifest/reply (retained
     * requests are ignored), or the Modbus RTU transport with a mailbox base (communication_rtu_mailbox.h), where one
     * FC16 carries a request and an FC03 reads the reply, bound to the requesting principal. */
    comm_error_t set_manifest_authority(const ManifestAuthority *authority);
    /* The revision the configuration owner has durably activated; moves forward only (false and unchanged when lower).
     * A delivery must be strictly newer. May be called before start(). */
    bool set_manifest_active_revision(uint64_t revision);
    /* Owner side: claims the committed manifest. False when nothing is committed, delivery is disabled or the adapter is
     * not running. The activation happens between claim and finish, outside the adapter. */
    bool claim_manifest(uint64_t now_ms, ManifestJob *job);
    /* Owner side: reports the outcome (0 = activated and verified durable). True when the job was the open claim;
     * false for a stale or foreign job. The reply, if the delivering connection is still live, is available through
     * take_mqtt_reply() right after this call. A connection change or a revoked principal never gets an answer. */
    bool finish_manifest(uint64_t now_ms, const ManifestJob &job, int status);
    /* After on_mqtt_message(): the reply that request produced, if any (at most one, cleared by the
     * next input, a connection change or this call). The driver publishes it at QoS 0, not retained. */
    bool take_mqtt_reply(comm_mqtt_reply_t *out);

    /* MQTT input: topic is NUL terminated, payload is not. Returns true if accepted. */
    bool on_mqtt_message(uint64_t now_ms, const char *topic, const uint8_t *payload,
                         size_t length, bool retained);
    void on_mqtt_connection(uint64_t now_ms, bool connected);

    /* Modbus RTU input: one complete frame (the driver delimits frames by bus silence).
     * Returns the response length written to response (0 = no response is sent). */
    size_t on_rtu_frame(uint64_t now_ms, const uint8_t *frame, size_t length,
                        uint8_t *response, size_t response_capacity);

private:
    struct Impl;
    Impl *impl_;
};

}  // namespace smarthome
#endif

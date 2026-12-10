#ifndef SMARTHOME_COMMUNICATION_MQTT_H
#define SMARTHOME_COMMUNICATION_MQTT_H

/* MQTT telemetry subscriber logic (private transport). The network client lives in the
 * driver layer and only forwards topic, payload and the retained flag.
 *
 * Payload (proposal, unverified against any producer): one plain decimal number per signal
 * topic, e.g. "-1500" or "75.5"; an empty payload or "null" means the signal is missing.
 * The heartbeat topic carries an unsigned counter that must change to count as a heartbeat.
 * Retained messages are ignored: a broker replaying old values on (re)connect must never
 * make them look fresh.
 *
 * The energy update topic (#104) carries every energy value as one JSON message
 * (smarthome.energy.update/1). Each message is written as one registry batch and proves the
 * source alive; a rejected message makes every value it feeds invalid, never the old ones.
 */
#include "communication_core.h"
#include "communication_energy_update.h"
#include "communication_mqtt_named.h"

namespace smarthome {
namespace detail {

class MqttBackend {
public:
    /* named_prefix: null or empty keeps the named operations (#70) off;. */
    void init(const comm_mapping_t *mapping, const char *named_prefix);
    /* Binds the consumer slots of the energy update (communication_gmr.h) when the mapping has
     * the update topic and the registry holds all of them; otherwise the list is not fed. */
    void bind_consumers(Core &core, uint64_t now_ms);
    bool named_topic_under(const char *topic) const { return NamedMqtt::topic_under(named_.prefix(), topic); }
    bool on_message(Core &core, comm_diagnostics_t &diag, uint64_t now_ms, const char *topic,
                    const uint8_t *payload, size_t length, bool retained, comm_mqtt_reply_t *reply);

private:
    bool dispatch(Core &core, comm_diagnostics_t &diag, uint64_t now_ms, const char *topic,
                  const uint8_t *payload, size_t length, bool retained);
    bool energy_update(Core &core, comm_diagnostics_t &diag, uint64_t now_ms, const uint8_t *payload, size_t length);
    const comm_mapping_t *map_ = nullptr;
    /* Mapping index fed by each message field, -1 when the mapping has no such signal. */
    int8_t energy_index_[ENERGY_UPDATE_FIELD_COUNT] = {};
    bool consumers_bound_ = false;
    energy_update_scratch_t energy_scratch_;
    energy_update_t energy_;
    uint64_t last_heartbeat_ = 0;
    bool heartbeat_known_ = false;
    NamedMqtt named_;
};

}  // namespace detail
}  // namespace smarthome
#endif

#ifndef SMARTHOME_COMMUNICATION_MQTT_NAMED_H
#define SMARTHOME_COMMUNICATION_MQTT_NAMED_H

/* MQTT named operations over the Global Memory Register (#70, proposal v1). Private to the
 * communication layer; display and application code never see MQTT.
 *
 *   in   <prefix>/<entity>/set    "v1;<seq>;<value>"       write one entity
 *   in   <prefix>/<entity>/read   "v1;<id>"                read one entity
 *   out  <prefix>/<entity>/ack    "v1;<corr>;ok" | "v1;<corr>;err;<code>"
 *   out  <prefix>/<entity>/state  "v1;<corr>;<value>"      answer to a read
 *
 * <entity> is the canonical registry name (never contains '/', '+' or '#'). The feature is off
 * unless a prefix is configured. Contract:
 *  - Only the exact paths above are claimed; any other topic below the prefix is not ours. Legacy
 *    telemetry/heartbeat topics must not lie at or below the prefix (the adapter refuses to start),
 *    so request and reply topics are disjoint from every legacy input.
 *  - <seq> of a set is a decimal sequence number, strictly increasing over ALL sets since the
 *    adapter started (one authorized writer; the counter is kept across broker sessions). A set whose
 *    seq is not greater than the last one is "replay" and changes nothing, however old it is: there is
 *    no window that can evict. A restart of the adapter starts again at 0 (no persistent counter).
 *  - Requests are accepted only from the current live session, retained requests are ignored.
 *  - Reply topic and payload are checked BEFORE anything is written, so an applied write can always be
 *    acknowledged. An ack is produced only after the registry accepted the write.
 *
 * Read-only directory (#71), same rules for ids, retained requests and sessions; one request, one reply:
 *   in   <prefix>/_dir/page   "v1;<id>;<after>;<rev>"   the next readable entity after handle <after>
 *   out  <prefix>/_dir/rows   "v1;<id>;<rev>;<handle>;<type>;<access>;<quality>;<nlen>;<dlen>;<ulen>;<more>"
 *        handle 0 = no further entity; access 1 readable, 2 writable by the transport; <rev> is the structural
 *        revision. A continuation (after > 0) must carry the previous <rev>; 0 is only valid with after 0.
 *        A changed directory is "busy", never a mix of two revisions.
 *   in   <prefix>/_dir/field  "v1;<id>;<rev>;<handle>;<n|d|u|m>;<offset>"   name, display name, unit or numeric metadata
 *   out  <prefix>/_dir/text   "v1;<id>;<handle>;<field>;<offset>;<total>;<chunk>"   at most 24 bytes of the string
 *        exactly as stored (not interpreted; a chunk may split a UTF-8 sequence, decode only after reassembly); for field
 *        m the string is "<mapped>;<address>;<words>;<wire>;<order>;<decimals>;<max_age_ms>" (the RTU metadata); an offset equal to the total is an empty chunk, beyond it "range".
 *   errors go to the same reply topic as "v1;<id>;err;<code>". Only entities the transport may read exist.
 * Nothing here can drive equipment: only entities whose descriptor lets the transport write them are reachable.
 */
#include "communication_core.h"

namespace smarthome {
namespace detail {

bool parse_decimal(const uint8_t *p, size_t n, bool *negative, int64_t *mantissa, int *fraction);

enum { kNamedPrefixMax = 32, kCorrMax = 12, kValueMax = 40 };

class NamedMqtt {
public:
    /* Empty or null prefix = disabled. A prefix is 1..32 of [A-Za-z0-9_/-], no leading, trailing or
     * double '/', no wildcard characters. */
    static bool prefix_valid(const char *prefix);
    bool init(const char *prefix);                 /* false: invalid prefix, feature stays off */
    bool enabled() const { return prefix_[0] != 0; }
    const char *prefix() const { return prefix_; }
    /* True if `topic` is the prefix itself or lies below it (a legacy input there would collide). */
    static bool topic_under(const char *prefix, const char *topic);

    /* True if the topic is an exact named request path (it is then fully handled here); a reply to
     * publish is left in `reply` (length 0 = none). `accepted` tells whether a write was applied. */
    bool on_message(Core &core, comm_diagnostics_t &diag, uint64_t now_ms, const char *topic,
                    const uint8_t *payload, size_t length, bool retained, comm_mqtt_reply_t *reply, bool *accepted);

private:
    bool directory(Core &core, comm_diagnostics_t &diag, uint64_t now_ms, bool is_page, const uint8_t *payload, size_t length,
                   bool retained, comm_mqtt_reply_t *reply);
    char prefix_[kNamedPrefixMax + 1] = {};
    uint64_t last_seq_ = 0;
};

}  // namespace detail
}  // namespace smarthome
#endif

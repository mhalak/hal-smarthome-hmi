# Water valve requests and gateway feedback

## AppDaemon integration reference

The [synthetic v1 exchange](../../../shared/fixtures/water-open-v1.json)
contains the live topics, a full five-second hold and exact result strings.
The host test compares it with the firmware state machine. Each frame is
one JSON message. Never publish the fixture to a live broker. For offline
tests set the fake UTC clock to each frame's `ts_ms` and advance the
monotonic clock by the difference in `ms`. The controller requires a matching
OFF/release within one second after ON/complete. Neither frame is sufficient
alone. Publish at QoS 0 with retain disabled. The native HA MQTT sensor
does not expose publisher identity or the original RETAIN flag. Enforce
publisher permissions on the broker and never consume cached startup state.
Cancel on disconnect or queue overflow. Reject malformed or duplicate keys,
unknown versions and timestamps at least 1000 ms from receiver UTC.
Require strictly advancing sample, UTC and arrival times with gaps under
1000 ms and cumulative timing drift below 500 ms. A press starts at zero.
Require a single-use ID and at least 5000 ms on both clocks before accepting
complete. The panel targets 5250 ms. Never rely on a fixed frame count.
The controller rechecks the safety inputs and advancing gateway evidence.
Reply only to the matching ID. A successful response requires confirmed
relay feedback. The panel also waits for a new non-retained Water snapshot.

## Private configuration

A private site build may bind the Water popup to one existing Modbus2MQTT
output. Standard live, bench and hwtest builds remain unable to control
equipment. Only commission it on a trusted network. Match the gateway
discovery record exactly. Restrict the panel to its telemetry and state subscriptions.
Grant panel writes only on the commissioned request topic. A shared
/set ACL cannot enforce OFF-only commands. Do not grant the panel write
access to a protected relay topic without an independent payload policy. Plain MQTT
does not authenticate individual messages or protect traffic from interception.

Use the live network settings and Water defaults with HMI_LIVE_TELEMETRY_ONLY
off, MQTT_USE_CUSTOM_CONFIG on, MQTT_EVENT_QUEUE_SIZE at least 4,
MQTT_POLL_READ_TIMEOUT_MS set to 50 (maximum 100),
HMI_GATEWAY_VALVE and HMI_MAIN_VALVE_CONTROL on. Set HMI_GATEWAY_BROKER
and HMI_GATEWAY_VALVE_BASE in the private sdkconfig. Do not publish the
site-specific build or configuration. A mismatched broker disables binding.
No command is sent on boot, connection, subscription, page open or recovery.

## Protected relay

The panel never writes an ON, toggle or unlock to the relay. Only the
protection controller opens the supply following a verified physical
reset, an authenticated hold or a verified manual request for its own manual lock. The
Water [snapshot](water-update-contract.md) reports
protection, gateway lock and pending operations separately. Physical
eligibility is informational only. Retained relay feedback alone cannot
authorize an operation or prove mechanical travel.

A commissioned OFF tap requires fresh telemetry, Disarmed, a ready
unlocked gateway, no pending operation and physical reset permission
explicitly false. A leak does not block OFF. The panel checks the request
again at dispatch. With a separately restricted route it sends ASCII 0
to the configured base plus /set at QoS 0 without retain or retry. A fresh
matching state after dispatch confirms relay feedback only. Keep independent
leak protection and an independent emergency close route active.

## Broker-authorized opening

Use a dedicated MQTT account on the panel, a separate AppDaemon identity
and a trusted TLS broker with verified certificates. Set `HMI_GATEWAY_BROKER`
to its exact `mqtts://` URI and `HMI_PANEL_MQTT_USER` to the dedicated
username in the private profile. An empty username disables the route.
Use the normal MQTT password setting. No separate panel key is needed.
The broker authenticates the device account. Physical access to the panel
is sufficient to initiate a request.

The panel publishes only to `hmi/water/open/request` for opening.
HA subscribes with its built-in MQTT sensor `sensor.water_hmi_request`.
AppDaemon receives the raw state via the HASS plugin and uses HA to
publish the result to `hmi/water/open/result`. Restrict writes to the
panel and HA respectively. Check all wildcard grants.

Configure `hmi_panel_open: true`, `hmi_panel_ingress: ha_mqtt_v1`
and the site's numeric `hmi_open_flow_entity` on the controller.
Require Armed, a fresh locked OFF relay, ready gateway, both reset
permissions, dry detectors, zero flow, no conflicting position and
no pending command. The controller checks a fresh register read and
the guard again before requesting combined unlock and ON.

Only `<gesture_id>:confirmed` and `<gesture_id>:failed` are recognized.
Require a matching, non-retained confirmation and fresh, consistent
Water state. Time out after 20 seconds without retry. A missing receipt
does not imply the valve stayed closed.

## Private development LAN, live requests only

On a trusted isolated development network the site build can instead set
`HMI_PANEL_DEV_USER` to a dedicated development account and leave
`HMI_PANEL_MQTT_USER` empty. This selects only the live request and
result topics above. Set the private `HMI_GATEWAY_BROKER`
to `mqtt://host` without a port. Settings may append exactly `:1883`.
The development connection has no encryption or broker identity proof.
Never reuse TLS credentials. Restrict who can access the network and
publish on each topic. Disable this profile when moving to Modbus.

The development profile cannot send direct relay commands, including OFF.
The popup offers DISARM while armed and one manual Open or Close action while disarmed. Keep independent
leak protection and an emergency close route active.


## Manual tap protocol

The commissioned request-only profile uses the same ACL, topics and v1 fields as DISARM.
A tap sends two consecutive QoS 0 non-retained messages with identical random ID, UTC
timestamp, target state and zero elapsed milliseconds. The first phase is
`manual_off` for OFF or `manual_on` for ON. The second is `manual_release`.
Require both edges within one second and reject stale, mismatched and replayed pairs.
There is no automatic retry. A single retained frame cannot complete a pair.

OFF requires Disarmed, idle, unlocked and ON. The controller uses the existing
guarded OFF plus lock operation. Only the matching confirmed OFF, lock and
gateway session establish manual ownership. ON requires Disarmed, locked OFF,
dry detectors, zero measured flow, no conflicting position, idle gateway,
physical permission false and panel eligibility true. The controller validates
its manual lock before sending guarded ON plus unlock. Loss of that proof or
a leak requires a fresh protected reset. Never infer mechanical position from
a command or from relay feedback alone.

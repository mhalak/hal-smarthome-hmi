# Water valve requests and gateway feedback

## AppDaemon integration reference

The [synthetic v1 exchange](../../../shared/fixtures/water-open-v1.json)
contains the live topics, a full five-second hold and exact result strings.
The host test compares it with the firmware state machine. Each frame is
one JSON message. Never publish the fixture to a live broker. For offline
tests set the fake UTC clock to each frame's `ts_ms` and advance the
monotonic clock by the difference in `ms`. An OFF/release may follow
completion and never operates the relay.

Use the existing ordered receiver. Require QoS 0, explicit non-retained,
non-duplicate delivery, a current subscription and one session per hold.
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
reset or an authenticated hold from a commissioned panel. The
Water [snapshot](water-update-contract.md) reports controller mode,
protection, gateway lock and pending operations separately. Physical
eligibility is informational only. Retained relay feedback alone cannot
authorize an operation or prove mechanical travel.

A commissioned OFF tap requires fresh live mode, Disarmed, a ready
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

| Mode | Panel publishes, AppDaemon subscribes | AppDaemon publishes, panel subscribes |
| --- | --- | --- |
| Test (default) | `hmi/water/open/test/request` | `hmi/water/open/test/result` |
| Live | `hmi/water/open/request` | `hmi/water/open/result` |

Restrict broker writes to the indicated publisher for each exact topic,
including other clients using wildcard permissions. Deny anonymous writes
and writes from shared accounts. Keep the two modes isolated and do not
bridge legacy button traffic. The panel requires a granted result subscription
in the current session. A SUBACK alone does not establish that the ACL
is exclusive. Verify broker permissions independently before commissioning.

Set `hmi_panel_open: true` and `hmi_open_flow_entity` on the controller.
Remove the legacy HA trigger and disable its fixture subscriber. Begin with
`dry_run: true` and `hmi_panel_live: false`. Live operation requires
`HMI_PANEL_OPEN_LIVE` on the panel plus `dry_run: false` and
`hmi_panel_live: true` in AppDaemon. A mode mismatch disables requests.

The Water hint `main_valve_hmi_open_permitted` must be explicitly true.
A live gesture also requires eligibility for physical reset, Armed, both
sensors dry, zero measured flow, ready locked gateway, OFF relay, no open
position feedback and no pending command. Unknown data blocks opening.
In test mode physical eligibility must be false. Interruption requires
a new press. Send the v1 JSON gesture below directly, QoS 0, retain false.
The panel allows dispatch jitter by completing at 5250 ms, strictly before
5750 ms. AppDaemon checks timing, replay, session, current and cached HA
readings, persistent latch, advancing register evidence and current guard.
Only it can request a guarded opening.

AppDaemon replies with exact ASCII `<gesture_id>:confirmed`,
`<gesture_id>:simulated` or `<gesture_id>:failed` at QoS 0 without retain.
The panel requires the matching ID, appropriate outcome for the current
mode and a fresh consistent Water snapshot. A missing result times out
after 20 seconds without retry. Confirmation concerns relay feedback only.
A missed receipt does not imply the valve stayed closed.

## Private development LAN, live requests only

On a trusted isolated development network the site build can instead set
`HMI_PANEL_DEV_USER` to a dedicated development account and leave
`HMI_PANEL_MQTT_USER` empty. This selects only the live request and
result topics in the table above. Set the private `HMI_GATEWAY_BROKER`
to `mqtt://host` without a port. Settings may append exactly `:1883`.
The development connection has no encryption or broker identity proof.
Never reuse TLS credentials. Restrict who can access the network and
publish on each topic. Disable this profile when moving to Modbus.

The development profile cannot send direct relay commands, including OFF,
or fall back to a simulation input. The popup exposes only the five-second
opening request. In addition to fresh Water and both controller permissions,
the panel requires a known OFF relay state and granted result subscription.
Keep an independent means of emergency closure. The controller must
validate the request on its existing broker connection. The TLS subscriber
described above cannot consume this development connection as configured.

## Legacy virtual Disarm button (simulation only)

An ESP-MQTT custom event posted during an idle socket read can wait for
the current poll to finish. The default 1000 ms poll exceeds the 250 ms
sampling interval. A shorter poll and room for one overlapping sample
keep the press and first heartbeat in order. Each sample still expires
after 500 ms in the queue. An early release removes all queued samples,
and a disconnect clears the gesture without replay.

The paired panel may publish simulation frames to `hmi/water/disarm_button`.
The receiver must independently restrict this input to dry run and expire
abandoned gestures. Never bind this input to a physical relay.

A frame is flat JSON delivered at QoS 0, retain disabled, without retries.
Example of a synthetic first frame

```json
{"v":1,"id":"00112233445566778899aabbccddeeff","state":"ON","phase":"press","ms":0,"ts_ms":1800000000000}
```

The random 32-character lowercase hex id identifies one gesture. The
monotonic elapsed time in milliseconds is measured from the press. The
timestamp is UTC Unix milliseconds at dispatch. The panel sends ON/press,
then ON/hold approximately every 250 ms, then one ON/complete after five
seconds of continuous touch. OFF/release ends the virtual press on early
release, loss of contact or completion. The last frame can be lost. Never
infer a completed hold from silence, a timer, or a release.

The receiver must check authentication and broker permissions, clock
freshness, strictly increasing hold times, continuity and the single-use
id. Reject retained messages, replay, reordered or incomplete gestures.
Expire a hold after a gap of one second or connection loss. Ignore any
completion without an uninterrupted gesture. Recheck simulation mode independently at completion.
The panel requires Armed, explicit dry run, a ready locked gateway, no
pending operation, physical permission false, relay OFF, no conflicting ON
or open feedback, dry sensors and measured zero flow. Loss of readiness
cancels the gesture, including a queued release. A fresh non-retained
Disarmed snapshot in simulation with the same interlocks and relay OFF
is displayed as Simulated. It does not confirm physical movement or
attribute the transition to a specific gesture. Timeout is 20 seconds.

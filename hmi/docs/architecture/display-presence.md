# Area presence and panel wake

Install [hmi_display_presence.yaml](../../../ha/blueprints/hmi_display_presence.yaml)
as a Home Assistant automation blueprint. Create one automation per HA area,
select the area and explicitly map its motion, occupancy or presence binary
sensors. Use the same HA area ID in the panel build, for example
`idf.py -D HMI_DISPLAY_AREA=test_zone build`. This is a private build setting.
Use an empty value to clear a previous CMake cache entry. An unassigned
panel stays lit and skips the presence subscription.

The live and gateway builds subscribe only to `hmi/display/presence/<area_id>`.
Panels in the same room can share the topic. The previous unsuffixed topic
is ignored. The automation publishes on state changes, at startup and every
15 seconds with QoS 0 and retain disabled. A v1 message is a UTF-8 JSON
object of at most 64 bytes with integer version 1 and one occupancy field.

| HA area state | Payload | Panel |
|---|---|---|
| All selected sensors are valid and at least one is on | `{"v":1,"occupied":true}` | Wake immediately |
| Every selected sensor in the area is off | `{"v":1,"occupied":false}` | Allow sleep after 60 seconds |
| Missing mapping, wrong area or class, unavailable or unknown sensor | `{"v":1,"occupied":null}` | Wake and stay on |

The GMR uses monotonic milliseconds. Repeated vacant heartbeats preserve
the first vacant timestamp. Unknown, malformed, retained or unsupported
messages on the assigned topic, MQTT loss and 45 seconds of silence all
invalidate vacancy and wake a dark panel. After recovery, start a new
60-second interval from the first confirmed vacant sample. Presence never
refreshes Energy, acknowledges alarms or commands equipment.

The touch controller and telemetry stay active. The wake gesture is consumed
until release. Each press keeps the display lit for five minutes. A critical
diagnostic or a wet Water sensor overrides sleep. A wet indication remains
latched until the same sensor reports dry. Only the backlight is switched.

## Physical verification

On an isolated test broker, verify no sleep before the first sample, then
publish vacancy every 15 seconds for 60 seconds. Confirm a dark panel,
continuing telemetry and immediate wake on occupancy. Repeat with a touch
over a harmless navigation control. Check that the page stays unchanged
until the second touch, then verify the five-minute timeout. Disconnect
while dark and check automatic wake. Repeat with null, a 45-second gap
and an invalid payload. Traffic for a second area must have no effect. Exercise critical and wet overrides only
with synthetic sources. Verify no relay requests and inspect UART for
`HMI_PRESENCE` and `HMI_DISPLAY` transitions.

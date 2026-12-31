# Water update v1

## Live RTU input

The [address ledger](../../../shared/config/hmi_modbus_register_map.v1.json)
defines five independent, read-only telemetry groups. A controller sends a
complete FC16 write per group, high word first. Each group has a nonzero
opening sequence, a validity mask and a matching closing sequence. Unset
bits mean unknown even if the payload is zero. Set bits allow zero, including
dry sensors and a stopped flow. Booleans must be 0 or 1. Reject unknown mask
bits, invalid ranges, partial writes and duplicate or old sequences without
renewing the last observation. Sequence ordering uses the positive half of
the 16-bit range and skips zero. After 30 seconds the group expires and the
next complete frame can restart its counter. A fresh group cannot renew
another group or the Energy heartbeat. The [display freshness rules](display-freshness.md#independent-water-groups)
use the meter timestamp for LAST and OFFLINE independently of these group deadlines.

| Start | Words | Contents |
|---|---:|---|
| 3000 | 18 | Flow, four volumes, two leak indications, relay, independent valve contact and protection |
| 3100 | 27 | Litres, age in days and two used percentages per filter. Both criteria can be unavailable. |
| 3200 | 17 | Softener measurements, observed regeneration settings and holiday flag |
| 3300 | 58 | Three filter descriptions, limits and prices, plus observed softener state |
| 3400 | 45 | Up to six maintenance records, newest first |

The last two groups are new proposals for controller integration. Each filter
description uses 16 bytes for a 1–15 character model padded with zeros, a
10-byte ISO date, capacity in litres, lifetime in days and price in cents.
The limits below also apply to RTU. Softener states 1 through 5 mean online,
offline, regenerating, holiday and fault. Use a clear bit for unknown.

Text uses ASCII, first byte in the high octet. Maintenance rows use the
14-byte WM1 row format. Each starts with 1I through 3I for installation,
1R through 3R for replacement or S+ for salt, followed by local YYYYMMDDhhmm.
Set consecutive bits from bit 0 for the supplied rows. Mask zero is a known
empty log. Missing or expired data carries no rows. The controller must
withhold expired source data. Neither the log nor any telemetry flag carries
permission to issue a command. The MQTT commissioning path remains available.

## Optional filter telemetry

For each installed cartridge send `filter1_volume_l` (nonnegative litres
through this cartridge since replacement) and `filter1_age_days` (nonnegative
whole days since replacement). Use the same suffixes for positions 2 and 3.
These readings are independent of percentage criteria. A missing or null
reading displays as unavailable. Zero is valid. Do not copy the cumulative
meter total, infer age from a rounded percentage, or assume a missing baseline.

Extend the same complete snapshot. For positions 1, 2 and 3 in pipe order use
`filter1_volume_pct` and `filter1_age_pct`, replacing the digit for each position.
Both are **consumed** percentages since replacement. HA owns the service baseline
and limits. Send numbers without a percent sign. Convert remaining life to used
life at the producer. Do not clamp overdue values to 100. Omit a criterion only
when not configured. For an enabled but unavailable criterion send JSON null
on every update. Zero is valid. Invalid scalar types, negative or nonfinite
values mark only that criterion unknown.

The numbered overview rows show litres and days against their own limits.
Used rounds the larger known percentage to a whole percent. Unrounded values
determine OK below 80, DUE SOON from 80, REPLACE from 95 and OVERDUE from
100. Overdue rows have a red background. The pipeline and list agree on
the known criteria, with a star on partial estimates. No known criterion
means UNKNOWN. A held snapshot cannot indicate OK. An expired snapshot
clears the estimate. These estimates do not measure pressure or blockage.

The dashboard and filter popup colour volume and age independently. Known
usage below 80% is green, 80% to below 95% yellow, 95% to below 100% orange
and 100% or above red. Missing criteria are muted. The dashboard star marks a
partial overall percentage. Popup rows align values and show separate bars
for the two criteria. The bars saturate at 100% while the text can exceed it.

Each filter may also supply the following optional scalar fields. Substitute
1, 2 or 3 for N. Send null for unavailable values.

| Key | Meaning |
| --- | --- |
| `filterN_model` | Cartridge code, 1–15 uppercase ASCII letters, digits or hyphens |
| `filterN_capacity_l` | Positive integer litre limit, up to 100000000 |
| `filterN_lifetime_days` | Positive integer calendar-day limit, up to 36500 |
| `filterN_price_cents` | Reference price in euro cents, integer 0–10000000 |
| `filterN_due_date` | Local YYYY-MM-DD. Earlier of time limit and projected capacity exhaustion using average daily consumption. Use the time limit alone without a usable consumption rate. |

The popup subtracts known usage from each limit independently, with a minimum
of zero remaining. Without an installation reading, volume stays unknown
unless a verified partial meter window is configured.

For filters in series on a single continuous meter, a private build may set
`HMI_WATER_FIRST_READING=YYYYMMDDHHMM:litres` from the earliest trusted
cumulative sample in local time. Verify continuity before provisioning.
Remove or update the setting if the meter changes. A live Water snapshot
and a fresh WM1 log must establish that the current cartridge was already
installed at that sample. Only the newest record for each slot counts.
Missing service records, newer replacements and totals below the sample
disable this fallback. A supplied cartridge reading, including zero, wins.
Where enabled, the overview subtracts the sample from the current total
in litres and uses the configured capacity to fill a missing volume ratio.
The result is a starred lower bound. The popup explains the shorter
measurement period and leaves remaining litres unknown.

Age and time warnings remain available. Omitted metadata does not carry over
to the next snapshot. No service event is generated by displaying these fields.

Synthetic complete example for host tests only

```json
{"v":1,"flow_lpm":0,"total_m3":5,"today_m3":null,"month_m3":null,"year_m3":null,"mechroom_leak":false,"main_valve_relay":"off","filter1_volume_l":325,"filter1_age_days":40,"filter1_volume_pct":32.5,"filter1_age_pct":40,"filter2_volume_l":800,"filter2_age_days":null,"filter2_volume_pct":80,"filter2_age_pct":null,"filter3_volume_l":970,"filter3_age_days":70,"filter3_volume_pct":97,"filter3_age_pct":70}
```

## Optional Water v1 status fields

The snapshot can report protection and the grouped leak alarm.
These fields are optional scalars. A missing, null or invalid value clears
that field. They never supply physical position.

| Key | JSON type | Meaning |
| --- | --- | --- |
| `main_valve_protection` | string | `armed` (red) or `disarmed` from the HA protection sensor |
| `main_valve_gateway_ready` | boolean | Controller has fresh gateway evidence |
| `main_valve_gateway_locked` | boolean | Actual gateway lock feedback |
| `main_valve_gateway_lock_pending` | boolean | Lock confirmation pending |
| `main_valve_open_pending` | boolean | Protected opening pending |
| `main_valve_open_permitted` | boolean | Physical reset eligibility only |
| `main_valve_hmi_open_permitted` | boolean | Panel eligibility for DISARM while Armed or manual ON after a confirmed manual OFF while Disarmed |
| `main_valve_leak` | boolean | Grouped leak alarm, true for wet, separate from the mechanical room |
| `softener_state` | string | `online`, `offline`, `regenerating`, `holiday` or `fault` from fresh device status |

Copy these booleans from the protection sensor attributes using the key without `main_valve_`. Publish null for unavailable or unverified values. Missing, null and non-boolean scalar values leave the corresponding flag unknown. Old publishers keep their meter readings but cannot authorize a command. Held readings clear all guard fields. The panel ignores legacy `main_valve_lock` and latch metadata. Disarmed and eligibility alone are insufficient for ON. The controller verifies ownership of the current manual lock. See [gateway policy](gateway-relay.md).

## Optional softener telemetry

These flat v1 fields are optional. Missing, null and invalid scalar readings
clear only the affected value. Zero and false are valid. The live status clears as soon as the Water frame is held.

| Key | JSON type | Meaning |
| --- | --- | --- |
| `softener_salt_pct` | number | Salt level, 0 to 100 percent |
| `softener_available_l` | number | Available softened water in litres |
| `softener_flow_lpm` | number | Flow through the softener in L/min |
| `softener_regen_days` | number | Days until the next regeneration |
| `softener_regen_pct` | number | Regeneration progress, 0 to 100 percent |
| `softener_regen_enabled` | boolean | Regeneration enabled, independent of progress |
| `softener_holiday` | boolean | Holiday mode enabled |
| `softener_salt_added_kg` | number | Cumulative logged salt additions in kg |
| `softener_refill_days` | integer | Local calendar days since the last recorded refill |

Numbers must be finite and non-negative. Salt additions and refill age can
remain available while the physical readings are unavailable. They never
supply the salt level. No command travels on the Water telemetry topic.
The [optional HA action](ha-actions.md) requests regeneration over a
separate panel-specific channel. Salt logging remains unchanged.

## Transport and meter

The live Water build subscribes independently to `hmi/water` at QoS 0 using the existing broker. One complete JSON object every five seconds, retain false. No heartbeat topic, writes, discovery or commands. The Water subscription is optional for Energy session readiness. Water does not refresh the Energy heartbeat.

Example with synthetic readings

~~~json
{"v":1,"flow_lpm":0.0,"total_m3":12.345,"today_m3":null,"month_m3":null,"year_m3":null,"mechroom_leak":false}
~~~

All seven keys are required once. The version is integer 1. Five non-negative finite JSON numbers or null represent flow (L/min), cumulative volume and consumption for the local calendar day, month and year (m³). HA owns the boundaries. The first periods may be partial. A null value clears only that reading. The separate mechanical-room water detector is true (wet), false (dry) or null (unknown). There is no fallback to another key. Optional main_valve_relay strings "on" and "off" indicate only relay state. All other values and missing or stale input show UNKNOWN. Additional scalar metadata is ignored. Relay commands never represent valve feedback. The regulator setting is independent of telemetry.

Optional `main_valve_position` accepts physical feedback only (`"open"` or `"closed"`). Missing, unknown or expired feedback falls back to the relay label. A live OFF relay or closed position greys the downstream pipe and equipment. This is a supply indication only. Positive measured flow during shutoff shows a red conflict and preserves the reading. With the supply active, positive measured flow animates the pipe. Zero flow alone leaves the supply coloured.

The fragment assembler uses the existing 2048-byte JSON buffer. A malformed complete snapshot clears the readings. Retained messages cannot refresh them. After 15 seconds or link loss the UI stops flow indication, hides relay and protection feedback and shows unknown leak status. The [display policy](display-freshness.md) holds numeric values through 60 seconds. Each accepted snapshot replaces the previous one atomically via the GMR Water data port. Only the active view renders changes. The port does not expose a writable register or a valve command.

For verification, check HMI_WATER subscription and accepted count in the local UART log. Valid bits 1, 2, 4, 8 and 16 correspond to flow, total, day, month and year. Leak codes 0, 1 and 2 mean unknown, dry and wet. Compare the panel to the same HA readings. Exercise stale, wet and invalid samples in host tests only.

The [optional main valve controller](gateway-relay.md) uses a separate
action request topic. It never writes to the telemetry topic. Relay feedback
comes only from a new snapshot. The separate [direct gateway profile](gateway-relay.md) uses Water for controller and gateway status and a dedicated topic for relay feedback.

## Physical cartridge labels

The optional build settings `HMI_WATER_FILTER_1`, `HMI_WATER_FILTER_2` and
`HMI_WATER_FILTER_3` identify the fitted cartridge in pipe order. Use short
ASCII labels of up to ten characters and check they fit at 800 × 480.
For example, the build setting `20 micron` displays as `20 µm`.
Recognised live cartridge models take precedence over local labels.
PP50M20BB, PP5M20BB and BL20BB display as 50 µm, 5 µm and Carbon respectively.
With missing or stale telemetry the local label remains visible if configured.
Otherwise only the position is shown.
The live view signals stale data below the meter and keeps the leak warning
in the sensor panel, including when a wet sensor has scrolled out of view.

## Panel gesture

In a commissioned profile, the **DISARM** button requests disarming and opening
through the [guarded v1 exchange](gateway-relay.md). Only continuous pointer
contact inside the button can complete the gesture. A cancelled gesture may
release the input but cannot produce a completion. A release alone never
authorizes opening. The popup uses the existing request and result topics.
It does not publish to a second button topic or write an equipment command
for this gesture. Standard profiles remain read-only.

# Live MQTT commissioning for Energy and Water

## Manual source switch

Open **Settings → Communication → Modbus**. Leave **Use Modbus RTU** off
for MQTT. Turning it on reveals the serial fields, Energy format and Modbus connection test. Turning it off keeps the saved serial profile available for later use.
To use the serial link, commission the RS485 pins in the build
and enter the panel address (1–247), baud rate and parity. Match **Energy format**
to the controller. Leave **v1** selected for the existing 30-register bank.
Select **v2** only when the controller sends the complete 122-register FC16
frame at 1000, including field quality and consumer slots. Choose
**Apply source** and restart the panel. **Test Connection** on the
Modbus tab checks the active Energy heartbeat without transmitting a request.
The selector refuses to enable RTU when the board pins are missing or reserved.

The separate eight-byte `comm/live_link` record contains the four-byte
Energy profile tag (HTR1 for v1 or HTR2 for v2),
RTU selection (0 or 1), slave ID, baud index and parity index. Baud indices
0–7 select 1200, 2400, 4800, 9600, 19200, 38400, 57600 and 115200. Parity
indices 0–2 select none, even and odd. The existing MQTT configuration and
credentials stay intact. A missing selector keeps the previous MQTT startup
path. Existing HTR1 records keep their original bytes and select v1.
Unknown tags and malformed records prevent communication until recovered.

Switching to MQTT retains the selected RTU format for the next switch back.
Before rolling back to firmware that only understands HTR1, select v1
with RTU enabled and apply it, then apply MQTT if needed. Check both choices
before restarting. Older firmware rejects HTR2 even when MQTT is selected.

RTU uses Energy at 1000, the existing Cabinet view and feedback, and
[Water telemetry](../architecture/water-update-contract.md#live-rtu-input).
It does not start Wi-Fi, MQTT, mapped register operations, a manifest
mailbox or command handlers. Switching back to MQTT is manual and requires
another restart. The RTU profile accepts optional
[panel UTC](../architecture/modbus-register-map.md#panel-utc-v1) from the
controller at 100–107. It has no motion input.

For a commissioned RTU bench, boot with time writes disabled and verify
`--:--`. Send a fresh UTC frame, check local time and the first Energy
history anchor, then pause just the time writes for several minutes. Verify
that time continues advancing. With dashboard writes paused, time updates
alone must leave telemetry expired. Restart on MQTT and verify SNTP sync.

## MQTT setup

The CI live variant runs the real telemetry adapter, not the development
simulator. The device accepts MQTT without a named management prefix. Configure
broker-side authorization for live telemetry: grant a dedicated subscriber read
access to the configured telemetry topics and deny
publication and all control topics. Prefer verified TLS; do not disable
certificate checks. Never commit the credentials, private topic map,
generated image or board backups. The NVS image is **not encrypted** by
this tool; protect it and the physical device accordingly.

## Energy source contract

All energy values arrive in **one MQTT topic**, chosen by the operator and
entered in **Settings → Sensors → Energy topic**. Every message on it is one
JSON object in the format `smarthome.energy.update/1`; the fields, units,
ranges and rules are in
[the energy update contract](../architecture/energy-update-contract.md) (#104).
There are no per-signal topics and no separate heartbeat topic.

Verify the source meter boundary, sign, unit and freshness on site. Positive
grid means import, negative export. Do not infer whole-house load without
verifying the metering topology. Publish a complete message at an interval
shorter than the configured source timeout (suggested 5 s, timeout 30 s). Do
not retain these messages: the panel ignores retained replays. Send `null`
(or leave out) a field whose source is unavailable or stale; never manufacture
zero or re-publish stale data as fresh. Publish again after reconnect.

Every non-retained message on the topic proves the source alive, including a
rejected one; values turn stale when no message arrives within the timeout.
A rejected message (bad JSON, unknown key, oversize, wrong version) marks
every value invalid; a bad value marks only its own field invalid. A value
with more decimals than allowed, or outside its range, is shown as invalid,
not rounded. The caller must still validate the source's own freshness, not
simply that messages arrive.

### CONSUMERS and PHASES card

The CONSUMERS card lists the `consumers` of the energy message (at most
eight), largest first, with `Other` last. A list that went stale or was sent
invalid is not shown in part: the card says `Consumer data stale` or
`Consumer data invalid`. Live data shows each consumer's power only; the
share bars and house ring segments need on-site verified consumer
boundaries.

The **kW | A** toggle at the top right of the top-right card chooses what it
and the history chart show. kW (the default after a restart) shows the
consumers, largest first, and the power chart. A shows PHASES, L1, L2 and
L3, and the three phase currents in the chart:

- Each row shows the phase current and its share of the fuse, for example
  `12.4 A` and `50 % of 25 A`.
- The bar is in the phase colour, amber above 80 % and red above 100 % of
  the limit.
- A phase without a current reading is estimated from its power at
  230 V and marked with `~`, for example `~2.0 A` from 460 W. A missing
  phase shows `--`.
- Under the rows: `Imbalance`, the spread between the most and the least
  loaded phase (needs all three), and `Fuse 3 x 25 A`.

Set the fuse in **Settings → Energy → Phase fuse** (default 25 A, 6 to
63 A in 1 A steps) and Apply; it survives a reboot.

## Water subscription and troubleshooting

The live build uses the same broker for a separate, read-only subscription to
`hmi/water` at QoS 0. Keep the configured Energy topic distinct. Grant the
panel read access to both topics when commissioning both dashboards. The
Water publisher sends a complete, non-retained [Water v1 snapshot](../architecture/water-update-contract.md)
every five seconds.

The MQTT icon can coexist with stale Water readings. Water subscription
failure does not block Energy, and Water messages cannot refresh Energy.

| Observation | What to check |
| --- | --- |
| Energy updates but Water stays blank | Look for `HMI_WATER subscription=granted` in the local UART log. For `refused`, check the broker permissions. For `failed`, check the client connection and subscription attempt. |
| Subscription granted but no readings | Check the publisher topic, retain flag and payload against the contract. Look for `HMI_WATER accepted=1` and an increasing count. Successful messages are logged for the first four acceptances and then every 60th. |
| Only one value is missing | Check for a null field and inspect the valid bits in the Water contract. A measured zero is valid. |
| Water shows STALE | At 30 seconds without a replacement, readings expire and the leak state becomes unknown. Check the publisher cadence. A disconnect invalidates the snapshot immediately. |

## Live history chart

The live firmware records its own chart history in one rolling buffer per
series (PV, house, grid and the L1 to L3 currents) at the finest chart
resolution: a slot every 1.25 minutes, 48 slots per hour, 1152 slots for
24 hours (about 21 KB of RAM; currents are kept to 0.1 A). Each slot is the
average of the valid samples received in it (one per second). Stale, invalid and missing samples do not count, and a slot without
any valid sample is a gap, not zero.

Tap the chart title to switch the time base: LAST HOUR, LAST 6 HOURS, LAST
24 HOURS, then back to the hour. Every base shows 48 points from the same
buffer, so zooming in keeps the detail:

| Time base | Points | Each point |
|---|---|---|
| 1 h | 48 | one slot (1.25 min) |
| 6 h | 48 | average of 6 slots (7.5 min) |
| 24 h | 48 | average of 24 slots (30 min) |

The firmware starts on 24 hours. The axis is relative (for example "-60m"
to "Now"). The current slot is shown as its running average; right after a
first boot it is a single dot.

Tap a red band to inspect the affected signals, status and recovery.
OFFLINE and INVALID interrupt only the affected traces. A timeout alone cannot identify the cause of an
outage. See [signal quality on the live chart](../design/energy_overview_v3.md#signal-quality-on-the-live-chart)
for sampling and checkpoint limits.

The history survives restarts and app reflashes (#100). Once Wi-Fi is up
the device sets its clock over SNTP (Kconfig `HMI_TIME_NTP_SERVER`, default
`pool.ntp.org`; the network must reach it). From the first sync the slots
run on wall-clock time and the chart is saved every 15 minutes to its own
flash partition `history`. After a restart the saved points come back in
their place; the time the device was off is a gap. Up to 15 minutes before a
power loss can be missing. Without a clock sync the chart works as before,
in RAM only, and starts empty after a restart. Erasing the whole flash, or
the `history` partition, clears the saved chart.

### Incremental history checkpoints

The application still submits a complete snapshot every 15 minutes. Version 2
keeps the header, running averages, signed readings, phase gaps and event
trailer. Each closed sample occupies a fixed row selected by its UTC slot
modulo 1,151. A normal 15-minute advance replaces 12 rows. The reader also
accepts chronological version 1 records, with or without the event trailer.

The background writer compares 256-byte pages on the dedicated partition.
It writes changed pages to their alternate keys, yielding between writes,
then publishes a single 32-byte `energy/chart_idx` record. Its bank bits
select the committed pages. The loader checks lengths and fingerprints before
handing the snapshot to the application for CRC validation. The first save
initializes all pages. Later writes depend on how much the history changed,
including offline intervals. Flash garbage collection can still cause stalls.

An older firmware sees only its original `energy/chart` record, if present.
The new writer leaves this key untouched. On re-upgrade, a changed legacy
record takes precedence over pages based on the earlier snapshot. A missing
legacy key or one with an invalid NVS type or oversized blob does not hide
a valid paged chart. Transient storage errors still trigger the boot retry.
Test rollback with synthetic readings. Check missing samples, signed grid
power, zero consumption and offline intervals before and after a reboot.

Hardware check (Codex): let the chart fill for at least 20 minutes after
the log line `Chart history on UTC`, then reset the board and confirm the
points return (`saved record restored`); power it off for a few minutes and
confirm a gap of that length; watch for a visible stall every 15 minutes.

## Offline provisioning

Create a private YAML file outside every Git worktree, using the following
synthetic shape. Replace each example using verified local settings:

```yaml
schema_version: 1
complete: true
communication:
  wifi_ssid: "Example WiFi"
  wifi_pass: "example-password"
  mqtt_uri: "mqtts://broker.example:8883"
  mqtt_user: "hmi-reader"
  mqtt_pass: "example-secret"
  t_energy: "example/energy"   # one topic, smarthome.energy.update/1
  hb_ms: 30000                 # source timeout
```

The earlier flat JSON configuration remains supported. YAML uses a strict
versioned envelope; duplicate keys, aliases, explicit tags and incomplete
backups are rejected. An older input with per-signal topics (`t_hb`,
`t0` to `t8`) still loads; those topics are checked and then dropped, so add
`t_energy`. Install the pinned host dependency:
```
python -m pip install -r requirements-hmi.txt
```

An optional `mqtt_cid` may override the generated client ID. The tool refuses
unknown keys (including control settings) and malformed values. Use the locked ESP-IDF 5.5.6 environment:
```
python tools/live_mqtt_provision.py /private/config.yaml /private/comm.bin
```
The tool uses the SDK's NVS generator, suppresses generator output, and
writes only a 0x6000-byte file in a private directory. It never flashes.
Keep the folder restricted to the operator.

## Private host backup / restore

Convert a complete provisioning input into a redacted YAML inventory:
```
python tools/live_mqtt_provision.py /private/config.json /private/backup.yaml --export-yaml
```
It omits both passwords, marks `complete: false` and cannot provision a board.
For a restorable backup explicitly opt into plaintext secrets:
```
python tools/live_mqtt_provision.py /private/config.json /private/full.yaml --export-yaml --include-secrets
```
Protect the file outside Git and use the normal provisioning command to
regenerate the dedicated partition image. This backs up the host input, not
the current device contents; no device export or on-screen editor is implied.

## Authorized USB commissioning only

1. Require green CI for the exact selected merged SHA and download its
   live artifact. Verify the artifact and binary hashes and confirm the
   partition table contains `comm_cfg` at 0x410000 size 0x6000. This is a new
   partition layout; flash the packaged bootloader, table and app together.
2. Identify the bench board, disconnect equipment paths, and keep a private
   verified full 8 MiB rollback image. This includes sensitive stored data.
3. Flash the exact live artifact with its packaged flash arguments. Separately
   program the generated 0x6000-byte image **only** into the verified
   `comm_cfg` partition at 0x410000. Do not erase the entire flash or replace
   the existing UI NVS at 0x9000. Confirm board identity, offsets and bounds
   before writing. Perform physical writes only with separate owner approval.
4. Cold boot; confirm the correct version, display and touch stability, MQTT
   connection, actual values matching the trusted source, signed grid,
   valid zero, stale/missing and reconnect. No demo numbers or control.
   Record main-task unused stack >= 2048 B. Restore the private rollback
   image if acceptance fails. Do not upload sensitive logs or images.

The live firmware reads namespace `comm` from `comm_cfg` only; it will not
fall back to any legacy settings. Bench and hwtest retain their previous
configuration paths. No separate provisioning data is shipped in CI.

## Transactional configuration record

The live firmware checks the dedicated partition's `comm/live_config` blob
first. Its fixed-size V3 record (`HLC3`, 493 bytes) carries the complete MQTT
configuration with the one energy topic; the magic/version is part of the
blob, not the NVS key. A stored V1 (`HLC1`, 781 bytes) or V2 (`HLC2`, 1357
bytes) record with per-signal topics still loads its connection settings,
without a topic, and the next save replaces it with V3 after checking that
the stored record is the one being edited. **After updating a device with an
older record, enter the energy topic once in Settings → Sensors and Apply.** Only a missing blob
permits the older per-key commissioning input. A malformed, unsupported,
or unreadable blob refuses communication rather than using old settings.
No normal firmware flash writes `comm_cfg`.

The configuration service validates a full candidate, writes one blob and
re-reads it. It reports verified new, verified old or recovery required.
The new snapshot takes effect at the next boot, not during an active session.
The record API is exposed through the live Settings GUI. See the private USB readback procedure below.
An explicit partition-only factory provisioning write replaces its entire
contents, including a previous transactional record; retain a private
backup before that operation.


## On-device communication settings

The shared status bar shows Wi-Fi strength for the MQTT transport. A red slash
means the station has no IP connection. A grey icon means the station is ready
but a signal reading is unavailable. The driver samples RSSI about every five
seconds. The first reading lights a coral dot below −80 dBm, one amber arc
from −80 dBm, two green arcs from −70 dBm or three from −60 dBm. Within
1 dB of a boundary the indicator holds its previous level to avoid flicker.

The purple and white MQTT icon with a mint dot indicates a connected broker
session over Wi-Fi. Loss of Wi-Fi or IP clears the signal reading and hides
MQTT. A broker disconnect hides MQTT. Energy and Water report data age
separately below the icons. Verify signal transitions, reconnection and
source expiry on the panel.

On MQTT the header clock shows Zagreb time (HH:MM) after the first trusted SNTP
sample and `--:--` before it. It keeps running during a link outage.
The clock uses CET/CEST for display only. Diagnostics and history keep UTC.

On the live firmware only, open the gear menu and choose Communication.
Enter the Wi-Fi SSID and password, then configure the broker in the MQTT tab. Scroll the
form and use the split on-screen keyboard: QWERTY on the left, a fixed
numeric block on the right (digits, dot, comma, plus, minus, colon and
backspace). Underscore, slash, colon, equals and at-sign are directly available
on the letter layout; ABC/abc changes case, and SYM exposes the remaining
printable ASCII punctuation. The numeric block remains visible in every
mode. The same keyboard is used for Cabinet and Diagnostics search. Both password fields are masked.
For a previously saved transactional record, a blank password retains the
stored password for the same Wi-Fi network or MQTT account.
On a legacy-only or uncommissioned device, enter the required fields.
The legacy strings remain usable until a valid transactional record is saved.

Use **Scan Wi-Fi networks** to pick an available SSID, or enter it manually
for a hidden network. **Apply Wi-Fi** and **Apply MQTT** validate and verify
their own section without saving unsaved changes in the other section.
A green check indicates verified storage for the displayed settings.
For an uncommissioned or legacy-only device, the first section is stored
as a draft; both sections must be saved before the live record is activated
on restart. The staged draft is excluded from USB export of active settings.

Enter the broker address and port separately. The default port is 1883 and
the TLS control selects the scheme. Supply credentials if the broker requires
them. Broker settings can be saved with the topic empty. Open
**Settings → Sensors** to set the source timeout and the energy topic.

Wi-Fi and MQTT tests check the running session after restart. Wi-Fi checks
station association and an IPv4 address. MQTT checks the broker connection
independently of telemetry subscriptions. The Modbus menu reports that RTU is unavailable in
the live MQTT firmware.
Cancel/Back or navigation timeout discards the unsaved draft. If the screen
reports recovery required, do not erase the partition; retain a backup and
investigate. A successful save shows a restart-required message; restart the
HMI manually to activate the new credentials and topics. The running MQTT
session is not modified by the editor.

Validate on the actual panel: scrolling, keyboard and masked input, cancel,
type `192.168.1.10`, `mqtt://192.168.1.10:1883` and `sensor.relay_12`
without switching to a numeric mode; check case and symbol switching,
backspace, cursor motion, and alternating alphabet/numeric inputs,
invalid candidate, persisted valid changes and restart, unchanged configuration
after normal application firmware flash, and stack headroom. Host-side YAML
export can also use a verified private device readback as described below.


## Private YAML backup of the current device configuration

After separate owner authorization for USB readback, confirm the board and
its actual partition table, disconnect equipment paths and stop the firmware
(ROM downloader). Keep the device quiescent during readback. Read only the
verified dedicated `comm_cfg` partition to a restricted local directory:

```
python -m esptool --chip esp32s3 -p PORT read_flash 0x410000 0x6000 /private/comm-readback.bin
python tools/live_device_backup.py /private/comm-readback.bin /private/current.yaml
```

The host reader accepts stable unencrypted ESP-IDF NVS v1/v2 images only;
it verifies written page, entry and data CRCs, ignores erased entries,
reassembles the indexed blob across pages, and validates the canonical HLC3 (or older HLC2/HLC1)
record; an older record yields its connection settings without topics. Legacy provisioning is accepted only when no transactional record
or chunks exist. Ambiguous/incomplete writes, corruption, unknown data or
unsupported formats fail closed; do not erase or attempt automatic repair.
The raw readback contains credentials, including possibly erased historical
values. Do not upload it, log its contents or store it in Git.

The default YAML is redacted (`complete: false`). To make a restorable
plaintext backup, explicitly add `--include-secrets` and choose a new
private output path. Files are never overwritten. Use restricted local
storage (or encryption at rest); on Windows enforce directory ACLs.

To restore without partition flashing, validate the complete YAML using the
existing host provisioning schema, enter its fields in Communication
Settings and explicitly Apply, then restart. This uses the device's verified
transactional record write and leaves unrelated settings untouched. For a full
record restore use the staged USB procedure below. Whole-partition
factory provisioning cannot guarantee an atomic restore.
Physical readback, restoration, and ordinary firmware flash persistence
remain hardware acceptance items.

### Staged USB import (live firmware)

Prepare the private binary envelope from a complete YAML backup:

```
python tools/live_device_import.py /private/current.yaml /private/import.bin
```

The 501-byte `HIM1` frame is four ASCII magic bytes, the canonical 493-byte
`HLC3` record and little-endian IEEE CRC32 of the preceding 497 bytes. The
editor also accepts an older 789-byte (`HLC1`) or 1365-byte (`HLC2`) frame;
it stages their connection settings and drops their per-signal topics. It
contains plaintext credentials; restrict it like the full YAML backup.
The configuration editor validates the complete frame, and stages it only
in an open editor session. Invalid frames leave the draft unchanged. Apply
remains the sole commit path; cancel discards the draft, and restart is
required for activation. Empty password inputs retain the imported secrets.
The checksum detects corruption only. Use a trusted computer and a direct
USB connection. Close serial monitors. Install pyserial on the host. Open
Settings → Communication → USB Import on the panel, then send within 30 seconds
using the native USB Serial/JTAG port (replace COM4 with your device).

```
python tools/live_device_import.py /private/current.yaml --port COM4
```

This sends one frame without a binary file. A successful host write does
not confirm receipt. Check SSID, broker, user, client ID, timeout and Energy
topic on the panel. Apply import replaces the entire connection record,
including both credentials. Cancel / Back discards unsaved edits. After a
timeout or invalid frame close the page and start again. Keep the prior
private backup for rollback by the same procedure.

Physical acceptance pending. Verify masked entry, cancel, interrupted transfer,
restart, failed credentials, reconnect, unrelated settings and persistence
across two app-only updates preserving comm_cfg. Keep hardware logs private.

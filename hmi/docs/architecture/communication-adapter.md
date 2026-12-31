# CommunicationAdapter (#16)

Status: core merged in #41; ESP-IDF service and RS485 UART driver merged in #45; the Wi-Fi/MQTT transport driver merged in #57; increment A of #54 makes the Global Memory Register (GMR) the owner of every value (this document describes all of them). The wiring to the Energy view is a separate increment, and GMR-backed read/write/discovery belongs to #54. No equipment control anywhere. Roadmap: #9.

## Paths

Exactly one path is active, chosen at boot by configuration (`modbus_rtu` or `mqtt`).
The generic production loader defaults to unassigned RTU. The live panel
retains the saved MQTT profile until Modbus is explicitly selected. See the
[manual source switch](../runbooks/live_mqtt.md#manual-source-switch).
An invalid selector blocks startup. A timeout cannot change the active transport.

```text
primary:      MQTT broker -> Modbus-MQTT gateway -> PE11 gateway -> RS485 -> HMI RS485 port -+
alternative:  MQTT broker -> HMI Wi-Fi MQTT client -------------------------------------------+-> CommunicationAdapter -> comm_live_data_t
```

Code: `hmi/firmware/components/communication/`. One public C++ class (`smarthome::CommunicationAdapter`) plus a C bridge (`communication_adapter_c.h`) over plain-C types (`communication_types.h`). The two transports are private (`src/communication_rtu.*`, `src/communication_mqtt.*`); both write into one shared store (`communication_core.*`), so canonical values come from a single decoder. The adapter reads no clock: every call carries a monotonic millisecond timestamp (wraparound safe). Calls must be serialised by the owner.

The inactive transport is never initialized and rejects input (counted in `inactive_input_rejected`). Domain logic stays downstream: the Energy evaluator (#15) consumes `comm_live_data_t`; mapping it onto `energy_snapshot_t` is the wiring increment.

## LiveData

`comm_live_data_t` is a fixed array of `comm_signal_t`: canonical `id`, `group` (`energy`, `water`, ...), `type`, `state`, `value` and `updated_ms`, plus `source` and a `generation` counter that changes on every accepted update.

| State | Meaning |
| --- | --- |
| `valid` | Reported by the source, in range, source alive and the value re-sent since the last loss. **Zero is valid.** |
| `missing` | Never reported, or the source reported it as unavailable. |
| `stale` | Had a value, but the source (or its session) was lost, or the signal exceeded its own `max_age_ms`. The old value is not exposed. |
| `invalid` | Not a number, finer than the mapping allows, wrong type, or outside the mapping's `min`/`max`. Never clamped. |

`value` is NaN unless the state is `valid`. Source state: `no_data` (no heartbeat yet), `alive`, `lost`.

Canonical value = `raw / 10^decimals`. Division by an exact power of ten is correctly rounded, so a register `2345` with 1 decimal and the MQTT text `234.5` give the same double bit for bit. Both transports call the same `decode_raw`.

## Freshness

- **Heartbeat, not change.** Publishers send changes only, so an unchanged value must not age out. Liveness comes from a heartbeat counter that must change; the source is lost when no new heartbeat arrives within `heartbeat_timeout_ms` (1 s to 10 min). A repeated counter value is counted but is not a heartbeat.
- **Loss is not forgiveness.** On heartbeat expiry, MQTT disconnect, or session loss, every signal turns `stale` and stays so until that signal is sent again. A returning heartbeat alone revives nothing, because values may have changed during the outage. Publishers must re-send the full state after an outage.
- **Expiry is applied before input is ingested** (and at every snapshot), so a late heartbeat can never reset the timer before the outage was noticed, even if nobody took a snapshot during it.
- **Retained MQTT messages are ignored** (counted), so a broker replaying old values on (re)connect cannot look fresh.
- **MQTT session guard:** messages count only while the driver reports a session (`on_mqtt_connection(true)` first). After a disconnect, or before the first connect, delivered messages are dropped and counted (`mqtt_dropped_disconnected`), so a delayed callback cannot restore liveness. The adapter cannot tell a late message of an old session from one of a new session after `connected` is reported again; the driver must stop delivering the old session's callbacks before it reports the new one.
- Optional per-signal `max_age_ms` for sources that publish periodically (0 = heartbeat only).

## Modbus RTU: HMI as slave, coherent updates

The HMI answers as a Modbus slave on its RS485 port and owns a small telemetry register bank. A master writing it delivers measurements; nothing in the bank drives an output.

| Offset | Register |
| --- | --- |
| 0 | `sequence_begin` |
| 1 | `heartbeat` (changing counter) |
| 2 | validity bitmask (bit per signal: 1 = reported, 0 = missing) |
| 3.. | signal data in mapping order (32-bit signals take two registers, `word_order` per signal) |
| `commit_offset` | `sequence_commit` |

**One transaction is one full bank refresh.** Writing register 0 opens a transaction; then every header and data register and finally the commit register must be written, in that order, with the same non-zero sequence number (one FC16 block or several FC06/FC16 writes). The adapter stages writes in a shadow copy and decodes only a complete transaction with `commit == begin`.

- Anything partial is rejected and the previous values stay (`rtu_incoherent_commits`): a missing word of a 32-bit signal, begin and commit alone, data written before its begin, or a commit that does not match.
- Sequence policy: a commit must be **newer** than the last accepted one in 16-bit serial arithmetic (a jump of less than half the range, wrapping past 65535 and skipping 0). The same sequence again is a counted duplicate (`rtu_duplicate_commits`) and refreshes nothing; an older one is rejected (`rtu_old_sequences`).
- After a source loss (heartbeat expiry) the sequence history is dropped so a restarted producer may begin at any number, but a heartbeat plus begin/commit cannot revive the shadow: only a full refresh makes values fresh again.

Supported functions: FC06 and FC16 into the bank. Reads (FC03/FC04) and every other function get exception 1; out-of-bank addresses get exception 2; malformed counts get exception 3. Broadcast and other slave addresses are ignored, CRC errors are dropped silently. A frame is not applied if the response would not fit.

## MQTT payloads (proposal)

One topic per signal with a plain decimal number (`-1500`, `75.5`); empty payload or `null` = missing; a heartbeat topic with an unsigned counter. Grammar is strict: no `+`, exponent, spaces, `5.` or `.5`. Anything unparseable, or finer than the mapping's decimals, makes that signal `invalid` and nothing else.

## Signal mapping

`shared/config/communication_signal_mapping.v1.json` is the versioned production mapping **proposal**. Canonical IDs follow the energy contract (`pv_power`, `grid_power`, `house_power`; watts; grid positive = import), followed by the optional per-phase meter readings `l1_current`..`l3_current` (U16, one decimal, A) and `l1_power`..`l3_power` (S32, signed W). Then come the values of the [energy update message](energy-update-contract.md) (#104): `pv_today_energy`, `house_today_energy`, `tariff_high_energy`, `tariff_low_energy` (U32, three decimals, kWh), `battery_power` (S32, W) and `battery_soc` (U16, one decimal, %). Each group was appended: the existing offsets, validity bits and GMR handles are unchanged, and the proposed bank grew to commit offset 29 (15 signals, GMR handles 1..15). The energy update topic is also `null` in the mapping. Every transport assignment is `null`: MQTT topics, heartbeat topic, RTU slave address and bank base. The adapter refuses to start a transport with an unassigned field (`unassigned_mqtt` / `unassigned_rtu`); starting the built-in production mapping fails by design. Bank offsets are an HMI-side layout proposal, not equipment registers. `shared/fixtures/communication/v1/test_mapping.json` is a synthetic mapping for tests only.

## Gateway compatibility (reference Modbus-MQTT gateway implementation)

Read from the source and docs, not run against hardware:

- It is a **Modbus TCP client** with an MQTT broker; it does not speak RTU itself. State topics are `{topic_root}/{entity}/state`, QoS 0, **retained**, published on value change only. That is why this design needs a heartbeat and ignores retained data.
- MQTT-to-Modbus writes go to holding registers (FC06, FC16, FC22) through entities with a `write` block, `{topic_root}/{entity}/set`, or the ad-hoc `{topic_root}[/{gateway}]/register` topic (single register, integer 0-65535, response on `.../response`). Slave IDs are 1-247.
- Its FC16 payload is **least-significant-word first**. The mapping's `word_order` must be set from the verified setup, not assumed.
- A single `register` command writes one register. A coherent multi-register update therefore needs either an FC16 entity covering the block or ordered single writes; the begin/commit sequence exists so out-of-order or interleaved writes are detected rather than trusted.

## Open items (not verified, do not guess)

1. PE11 mode (Modbus TCP to RTU bridge), bus ownership, and whether the HMI may be an RTU slave on the installed bus; the free slave address.
2. Physical UART and DE/RE pin ownership on the Waveshare board, baud rate and parity (the pins are unassigned `-1` in `Kconfig.projbuild`), and the measured RX-timeout silence (see above).
3. Whether the gateway can write the bank in order (begin, data, commit), as an FC16 block or with ordered writes; whether it needs an extension. No new gateway service by default.
4. Production topics and the payload format a real publisher uses, and the heartbeat source.
5. Word order of the installed path, and signal list beyond energy.
6. Whether a master expects to read the bank back (FC03 is unsupported today).

## ESP-IDF service (`esp/comm_service.c`)

Compiled into every firmware build so the locked CI builds type-check it, but inert by default:

- `CONFIG_HMI_COMM_ENABLE` defaults to **n** (production and bench). With it off, `comm_service_start()` returns `COMM_ERR_DISABLED` before touching UART, Wi-Fi or storage.
- When enabled, it still starts nothing until the installation is assigned. Settings come from the NVS namespace `comm` (read-only; never erased or written by the service) through `comm_settings_load`, which fails closed: every missing assignment is `unassigned_*` and a malformed value is `setting`. A storage fault is an error, not "absent".
- RS485 pins are build configuration, `-1` (unassigned) by default: `HMI_COMM_UART_PORT/TX/RX/DE`. The board wiring has not been verified; do not fill them in from a guess.
- **Pin and port policy** (`comm_uart_open`, host-tested against a fake driver). Before any driver call it rejects: unassigned pins, baud or parity; a port that is the console or out of range (UART0 is not offered); duplicated TX/RX/DE; and any pin that is not a usable ESP32-S3 GPIO, is a strapping, USB, flash/PSRAM or default-console pin, or is on the list `main` passes in (display RGB, touch reset, I2C). Then it asks whether the port already has a driver: if so it fails with `driver` and touches nothing. It deletes a driver only if it installed that driver itself and a later setup step failed; a failed install deletes nothing.
- **Frame boundaries come from the UART, not from task timing.** The driver installs the UART event queue and programs the peripheral's RX timeout (`COMM_RTU_RX_TIMEOUT_SYMBOLS` = 3). A `UART_DATA` event with `timeout_flag` means the line went idle and ends the frame. Parity, framing, break, FIFO overflow and ring-buffer-full events poison the frame in progress (FIFO/ring overflow also flush the input and the event queue); everything up to the next boundary is dropped, which resynchronises the receiver on silence. A late task therefore cannot merge two frames the hardware saw as separate, and a frame over 256 bytes is dropped whole. Host tests drive the framer and the adapter with the same sequence of data chunks, boundaries and line errors: two valid frames separated by a gap, the same bytes without a gap (rejected), a partial frame, chunks split mid-frame, a line error or overflow followed by a valid frame.
- **Not established by any test:** the real inter-frame silence. The value 3 is the one esp-modbus uses, which lies between the 1.5 and 3.5 character limits if the chip's "symbol period" is a character, but whether it is a bit or a character on this chip, and how DE switching and turnaround behave at the installed baud rate, must be confirmed on the bench with a scope or logic analyser before the path is accepted. Any value that ends a frame between 1.5 and 3.5 characters of idle is correct; a wrong value fails safe (frames rejected by length/CRC), never by applying merged data.
- All adapter calls are serialised by one mutex; `main.c` calls `comm_service_start()` after the UI is up, and a refusal is only logged.
- Transport `mqtt` starts the Wi-Fi/MQTT driver (next section). Exactly one transport is ever started: in MQTT mode the UART is not touched, in RTU mode Wi-Fi is not started, and there is no automatic failover.

### NVS keys (namespace `comm`, strings, keys at most 15 characters)

| Key | Meaning |
| --- | --- |
| `transport` | `modbus_rtu` (default) or `mqtt` |
| `hb_ms` | heartbeat (source) timeout, 1000-600000, default 30000 (the energy contract's 30 s) |
| `rtu_slave`, `rtu_base` | slave address 1-247 and absolute address of bank register 0 |
| `rtu_energy_v` | absent or `1` keeps the legacy bank. `2` selects [Energy RTU v2](modbus-register-map.md#energy-rtu-v2) at base 1000. Requires 122 words in one FC16 and all 31 Energy entities. |
| `rtu_baud`, `rtu_par` | standard baud rate; `none`, `even` or `odd` |
| `t_hb`, `t0`..`t15` | MQTT heartbeat topic and the topic of signal N in production-mapping order (not read by the live-only variant) |
| `t_energy` | the one MQTT topic of [energy update messages](energy-update-contract.md) (#104); exclusive with `t_hb` and `tN`. The live-only variant uses only this one |

The live RTU profile also accepts the optional [panel UTC block](modbus-register-map.md#panel-utc-v1)
for either Energy format. The adapter exposes the time anchor with its
snapshot. The system manager supplies it to the header and Energy history.
Signal freshness and command authorization keep their own clocks.

Network keys, read only for `transport=mqtt` (all strings; an absent key is "unassigned", a present but malformed or empty one is `setting`):

| Key | Meaning |
| --- | --- |
| `wifi_ssid` | 1-32 bytes. Required |
| `wifi_pass` | 8-63 printable characters; absent means an open network |
| `mqtt_uri` | `mqtt://host[:port]` or `mqtts://host[:port]`. No path and no embedded credentials. Required |
| `mqtt_user`, `mqtt_pass` | broker credentials; a password needs a user; absent means anonymous |
| `mqtt_prefix` | optional topic prefix of the MQTT named operations (#70); absent = off |
| `mqtt_cid` | client id, 1-32 of `A-Za-z0-9_-`; absent derives `hmi-<last 3 MAC bytes>` |

Credentials live only in NVS: never in Git, never logged, never in diagnostics. Wi-Fi is configured with `WIFI_STORAGE_RAM` so the driver does not copy them anywhere else. Topics alone are not enough: without SSID and broker the driver reports `network` and starts nothing. The live-only variant reads from the dedicated `comm_cfg` partition at 0x410000 (size 0x6000), never the default NVS. See the [private USB provisioning runbook](../runbooks/live_mqtt.md). Other variants retain the legacy default NVS path.

## MQTT driver (`esp/comm_mqtt_driver.c`, logic in `src/communication_mqtt_session.cpp`)

The glue only forwards events; everything that can go wrong is in the portable session module and host tested.

- **Receive, plus replies to named requests.** The only thing published is the reply to a named operation (see below; off unless a prefix is configured). Nothing controls equipment. Subscriptions are QoS 0 with a clean session: every connect subscribes again and the heartbeat, not delivery guarantees, decides freshness.
- **Subscription plan:** the energy update topic when one is configured (then no heartbeat or signal topic exists), otherwise the heartbeat topic plus every assigned signal topic; plus the two named-operation filters when a prefix is configured, nothing else.
- **Energy update topic.** The consumer list goes to the eight consumer slots in the same batch (`Core` "extras": bound at start when the registry holds all of them, stale with the mapped signals, owned by the transport so a named write is denied). Every non-retained message on it counts as the heartbeat. Its JSON payload is parsed by `communication_energy_update.h`, and every mapped field is reported in one staged batch with one receive time; a rejected message makes every field `invalid` (`mqtt_bad_payload`, `updates_rejected`). The live-only variant refuses to start with heartbeat or per-signal topics.
- **Session generation.** Each broker connect begins a new session. Subscription acknowledgements from an earlier session, partial messages and late data are ignored. A fragment that arrives with no active session is dropped and counted.
- **Ready means all subscriptions granted.** The adapter is told "connected" only after every subscription was acknowledged. A subscription that cannot be sent or is refused fails the session: it is never reported connected, and the failure is counted (`mqtt_subscribe_failed`). Until ready, data is dropped by the adapter and counted (`mqtt_dropped_disconnected`).
- **Fragments.** The client delivers large payloads in pieces (topic only on the first). Buffers are fixed (topic 96 bytes, payload 2048 bytes, the energy update limit; other topics keep the 64-byte limit). A payload over the limit arrives as one unparsable payload, so the signal becomes `invalid` instead of silently keeping an old value (`mqtt_oversized`). Missing first fragment, wrong offset, changed total, overrun, empty or too long topic: the message is dropped and counted (`mqtt_malformed_fragments`); a new first fragment replaces an unfinished message (`mqtt_aborted_messages`).
- **Disconnect and reconnect.** Wi-Fi loss or a broker disconnect ends the session at once and tells the adapter, which marks everything stale (loss clears freshness). Wi-Fi reconnect uses a 1 s doubling delay capped at 30 s; the broker client reconnects itself (5 s). Retained messages replayed after a reconnect are ignored by the adapter, so they can never look fresh.
- **TLS.** `mqtts://` uses the IDF certificate bundle and is refused when the build lacks it. No other trust configuration exists.
- **Not verified here, needs the bench:** that the SUBACK return codes reach `MQTT_EVENT_SUBSCRIBED` in this IDF's client (if not, a refused subscription shows as a silent topic: stale, never wrong data); a subscription that is never acknowledged keeps the session not-ready until the next reconnect (there is no ack timeout yet); Wi-Fi coexistence with the RGB panel and LVGL load; the real broker, topics and payloads (open item 4).

## Values live in the Global Memory Register (#54, increment A)

The adapter no longer owns current values. Both transports translate input into **registry writes**; a dashboard reads the same entities through the GMR API. The adapter keeps only transport-local state: sequence history, heartbeat and session state, framing, the staging of the input being processed, a one-bit "I wrote this entity" flag per signal and, briefly, reports that wait for the first heartbeat (below). None of that is readable as a value.

- **Binding, not registering.** `comm_config_t.registry` is required (no hidden global). At start every mapped signal is bound by canonical name `<group>.<id>` (`energy.pv_power`, ...) to an entity that must already exist; a missing entity, wrong type, a TTL different from the mapping's, a plausibility range narrower than the mapping's, or an entity the transport may not read and write fails with `gmr`, and nothing starts.
- **One shared bootstrap.** `comm_gmr_bootstrap_energy()` (`communication_gmr.h`) registers every production mapping signal (handles 1..15) and the eight consumer slots of the [energy update](energy-update-contract.md) (#104, handles 16..31: a TEXT name and an F64 power in W each), **all or nothing**: the registry cannot roll back, so the whole group is checked first (name, slot, descriptor, capacity) and a conflict registers nothing. The check and the registration are not one atomic step, so it is called from one task (service start). It registers: F64, unit W, readable by every actor, writable only by `GMR_TRANSPORT`, no Modbus range, no MQTT topic. The service calls it, and the Energy dashboard (#51) is expected to call the same function; a compatible duplicate registration is idempotent, so neither depends on the other. Explicit handles `1..3` (`COMM_GMR_ENERGY_FIRST_HANDLE`) are a **proposal** pending agreement in #54. The three-signal map is a compatibility bridge, not a production truth.
- **One atomic batch per input.** A committed Modbus bank refresh, or one MQTT message, is staged completely and written with a single `gmr_write_batch`: readers never see half of a bank. A batch refused by the registry changes nothing and is counted (`gmr_write_failures`, `gmr_last_result`).
- **Registry acceptance is part of the transaction.** A refused batch is never acknowledged: an MQTT message is reported as not accepted (`updates_rejected`, no `updates_accepted`), and a Modbus frame is answered with exception 4 (server failure) instead of an echo. The RTU sequence does not advance, so the same commit can be sent again once the cause is gone. Reports staged for a refused batch are dropped (they can never surface later under a newer receive time); reports held for the heartbeat are kept.
- **Stop and failed start fail closed.** `stop(now_ms)` (and a restart) first marks everything this adapter wrote as stale, at the given monotonic time, because after a stop no tick would ever age those values out (entities with `max_age_ms = 0` have no TTL). If the registry already holds a later receive time for an entity, it is marked stale at that time. Other owners' entities and entities never written stay as they are. A refused source-loss write is retried on every expiry pass and a snapshot never shows such an entity as valid (the retry itself cannot be forced by any test, only the single-entity fallback is).
- **Service start order.** Adapter, then the expiry tick, then the driver: data can never arrive without a tick running. If the tick cannot start no driver is started; if the driver fails (it cleans up after itself) the tick is stopped and the adapter stopped with the invalidation above.
- **Clean start.** `start()` writes every bound entity as missing at the start time: a new adapter has no data until its source proves alive, even over a registry that still holds an earlier run. A start time behind the registry's newest sample is refused (`gmr`).
- **Freshness is unchanged in meaning.** Receive time is the registry's monotonic clock, now **64 bit** end to end (the earlier 32-bit clock wrapped after 49.7 days and is not promoted blindly). Source loss (connection drop or heartbeat timeout) writes every entity this adapter wrote as stale in one batch, values stay stale until sent again, a heartbeat alone refreshes nothing, and entities it never wrote or that belong to others are left alone. A report that arrives before the first heartbeat (or after a loss, before the heartbeat returns) is written as stale and applied, with its own receive time, when the heartbeat arrives; reports held back before a loss are dropped. Per-signal `max_age_ms` is the registry's TTL.
- **Tick.** The registry knows nothing about the heartbeat, so the service runs `comm_adapter_tick()` every 500 ms (`esp_timer`) to apply heartbeat expiry and registry TTL independently of any reader. Staleness therefore becomes visible within one tick period (500 ms) of the timeout, not instantly.
- **Compatibility snapshot.** `snapshot()` and `comm_service_snapshot()` read the registry (one `gmr_read_batch`); `generation` is the registry's value generation and `updated_ms` the sample's receive time. An unreadable registry yields missing, never a value.
- **Found while doing this:** a clock that read earlier than the last heartbeat made the unsigned age huge and caused a false source loss (also in the 32-bit version). Expiry now ignores a clock behind the heartbeat, and a registry write with an earlier time is refused and counted instead.
- **Not in increment A (see the later sections for B and C):** directory and manifest provisioning, any physical address or topic mapping. `gmr_global()` allocates its default capacity (about 60-70 KiB for 128 entries according to its documentation) only when the service is enabled; real heap on the board is not measured.

## Registry-mapped Modbus operations (#54 B2, #69)

Besides the legacy begin/commit bank (unchanged), Modbus RTU serves entities that the registry maps to physical words (`modbus_mapped`, wire type, word order, decimals; see `global-memory-register.md`). Telemetry only: nothing here drives equipment, and no production address is assigned.

- **Reads (FC03/FC04, same data).** The request must cover whole values. Every entity is resolved by `gmr_find_by_modbus` and read in one `gmr_read_batch_fenced`, so the answer is coherent. If any entity is missing, stale or invalid the whole read is **exception 4**: a non-valid value is never returned as a plausible number or zero. A true zero that is valid is returned. Quality as readable metadata follows the #53 directory contract and is not implemented here.
- **Writes (FC06/FC16).** The whole request is resolved and converted first (`comm_wire_decode`: exact scaling, wire and type range, descriptor range) and then applied as one `gmr_write_batch_fenced`. Nothing is written if any part is refused. A multiword value cannot be written by FC06 or partly. A value that is not exactly representable or out of range is exception 3. Only entities whose write mask contains the transport can be written; the entity must also be describable by the transport. The registry refusing the batch (for example a clock behind its own) is exception 4, never an echo, and is counted (`gmr_write_failures`).
- **Exceptions.** 2: unmapped, starts or ends inside a value, not readable/writable by the transport, an entity the legacy bank feeds (one producer path per entity), or any touch of the legacy bank window by the mapped path. 3: bad count or value. 4: not valid, cannot be encoded, or refused by the registry. 6: the directory changed under the operation, or a mapped write without a live session.
- **Atomic revision fencing.** The revision returned by each lookup must be the same for the whole request, and the read or write is fenced with it: the registry compares it under the same lock as the operation, so there is no check-then-act gap (`GMR_CONFLICT` becomes exception 6). A real directory change inside one request cannot be provoked from outside the registry, so this is covered at GMR level and by code review, not by an adapter test.
- **Freshness and session liveness.** A mapped write is accepted only while the source is alive in the **current session**, i.e. after a heartbeat and before expiry or loss (`Core::source_alive`). Without it the write is **exception 6** (busy, retry), nothing is written and it is counted (`rtu_source_not_alive`); request errors (2/3) are still reported first. So a value can never become VALID with no heartbeat, even with a descriptor TTL of 0, and a writer after a loss must re-send its values once the heartbeat is back; a heartbeat alone revives nothing (old values stay stale). Reads need no heartbeat but only ever return VALID values. On source loss, and on stop or a failed start, every entity written this way is marked stale like the bound ones (`mapped_written` is a bounded bit set by handle).
- **Address space.** A request that would run past 0xFFFF is refused whole (exception 2) before any lookup; addresses never wrap to 0.
- **Dynamic membership.** The mapped path never serves the legacy bank window, so an entity added to the registry later with a mapping that lands in or across the window is unreachable through it (a write inside the window is a plain bank write; a straddling request is refused). The start check cannot see later additions; the reserved range for the runtime directory is to be coordinated with #53, and the runtime directory is not enabled.
- **Start.** A mapped entity whose words overlap the legacy bank window makes the RTU start fail with `layout`. MQTT does not care about physical mappings.
- **Limits.** At most 16 entities and 64 words per request. Working buffers live in the heap-allocated adapter, and the service answers into a 256 byte buffer on a 6 KiB task stack (not measured on the board).
- **Diagnostics.** `rtu_mapped_reads/writes`, `rtu_access_denied`, `rtu_write_rejected`, `rtu_unavailable`, `rtu_revision_conflicts`, `rtu_source_not_alive`.

## MQTT named operations (#54 C, #70) - proposal v1

Registry-addressed requests over MQTT, off unless the NVS key `mqtt_prefix` holds a valid prefix (1..32 of `A-Za-z0-9_-/`, no leading, trailing or double `/`, no wildcards). MQTT transport only; no production topics are assigned and nothing can drive equipment: only entities whose descriptor lets the transport write them are reachable.

| Direction | Topic | Payload |
|---|---|---|
| in | `<prefix>/<entity>/set` | `v1;<seq>;<value>` |
| in | `<prefix>/<entity>/read` | `v1;<id>` |
| out | `<prefix>/<entity>/ack` | `v1;<corr>;ok` or `v1;<corr>;err;<code>` |
| out | `<prefix>/<entity>/state` | `v1;<corr>;<value>` (answer to a read) |

`<entity>` is the canonical registry name (no `/`, `+`, `#`). `<corr>` echoes the request's `<seq>` or `<id>` (`<id>` of a read: 1..12 of `A-Za-z0-9_-`). TEXT entities and write-only entities (the transport cannot describe them) are not part of v1 (`err;denied`).

- **Disjoint topic sets.** Only the exact request paths above are named operations; any other topic below the prefix (including `.../ack`, `.../state`, extra segments) is not claimed and is treated like any unknown topic. At start the adapter **refuses** (`COMM_ERR_DUPLICATE_ID`) a configuration in which the heartbeat topic or a signal topic equals the prefix or lies below it, so a reply can never be taken for telemetry or a heartbeat and no legacy input can match a request pattern. The HMI subscribes only to `<prefix>/+/set` and `<prefix>/+/read` (QoS 0) and never to its own replies: no echo loop.
- **Replay contract (strict sequence, no window).** The `<seq>` of a set is a decimal number (1..15 digits, no leading zero), strictly increasing over **all** sets since the adapter started and kept across broker sessions. A set whose number is not greater than the last one is `err;replay`: nothing is executed and no sample is refreshed, however old the request is. There is no cache that can evict, so overflow cannot reopen a replay. Any well-formed, in-order set consumes its number even if refused (the writer must use a higher one). The model is **one authorized writer**; a restart of the adapter starts the counter again (no persistent counter), so the writer should treat an HMI restart as a new run. Reads are idempotent and carry no sequence. Retained requests are ignored (counted) and do not consume a number.
- **Live session.** A write is accepted only with a heartbeat in the current session and no expiry or loss (`err;not_ready`), the same rule as mapped Modbus writes; a heartbeat alone revives nothing. Written entities go stale on loss and stop. An entity the legacy mapping feeds has one producer path (`err;denied`).
- **Reply is checked before anything is written.** Both reply topics (`ack`, `state`) must fit the 96 byte reply topic buffer; otherwise the request is dropped as malformed (no reply, counted) **before** the registry is touched, so an applied write can always be acknowledged. Reply payloads fit by construction.
- **Atomic and fenced.** One registry revision is read first and the read or write is fenced with it; a directory change in between is `err;busy`. The write is a single batch and the **ack is produced only after the registry accepted it** (a refusal, e.g. a clock behind the registry's, is `err;refused` and counted).
- **Numbers (one grammar, both directions).** `-?(0|[1-9][0-9]*)(.[0-9]+)?`, at most 40 characters: no `+`, exponent, spaces, NaN or Inf. BOOL is exactly `0`/`1`; I32/U32 are exact integers in range. F32/F64 are parsed with `strtof`/`strtod` (correctly rounded to the nearest value of the type, not "exact") and written as the shortest plain decimal that parses back to the **identical** value; the formatter's output is also run through the same parser. A value with no such form within 40 characters (very large or very small magnitude, NaN, Inf) is `err;unavailable` on read, never mangled, for example 1e20, 1e-30 and FLT_MAX are representable, 1e-40, 1e300 and DBL_MAX are not (see the round-trip test). A text longer than the grammar allows, or outside the descriptor range, is `err;range`.
- **Reads** return only VALID values: missing, stale or invalid is `err;unavailable`, never a plausible zero; a valid zero is `0`. Quality as separate metadata stays with the #53 contract.
- **Reply fence (driver).** Replies are QoS 0, not retained, published right away (never stored). The request and its reply belong to one session generation: the driver captures the generation with the reply and publishes only if that session is still the active one (`comm_mqtt_session_reply_valid`). A new session begins in `MQTT_EVENT_CONNECTED` on the same client task, after the data handler returns, so a reply cannot cross into it; an end of session noticed from the Wi-Fi side between take and publish drops the reply. The adapter also drops an untaken reply on every connection change.
- **Error codes**: `bad_request`, `unknown`, `denied`, `not_ready`, `range`, `unavailable`, `busy`, `replay`, `refused`. A request without a usable id gets no reply (`mqtt_named_malformed`).
- **Diagnostics**: `mqtt_named_requests/ok/errors/retained/malformed/replays`.
- **Not verified here (needs CI/bench)**: that `esp_mqtt_client_publish` from the event handler behaves as in the IDF examples, the Wi-Fi/RGB load, the exact interleaving of a Wi-Fi-side session end with the client task, and any real broker, ACLs or topic policy. The wire format is a proposal awaiting the owner's answers on #70.

## Registry operations parity fixture (#76)

`shared/fixtures/communication/v1/registry_ops_parity.json` is one checked-in fixture executed through BOTH registry paths, each on its own registry: the mapped Modbus RTU operations (FC16 writes, FC03 reads) and the MQTT named operations (`set`/`read`). Each step names the entity, the canonical text (MQTT), the register words (RTU) and the expected **result class** (`ok`, `range`, `unavailable`, `denied`, `unknown`); the RTU exception codes map as range=3, unavailable=4, denied and unknown=2 (one code), MQTT keeps them distinct. Reads must return the same text and registers, and at the end both registries must hold identical typed values bit for bit. It covers valid zero, sign and range edges, two-word values in both word orders, boolean, a read-only entity, a never-written entity and an unmapped one. The entities, addresses and prefix are synthetic and for tests only; the harness is `hmi/tests/unit/communication/parity_cases.cpp`. A real directory or manifest fixture (#71) would be added to the same folder.

## Read-only RTU registry directory (#71)

Discovery over Modbus RTU, read-only and **off by default**. One deployment setting, `rtu_dir` (NVS; `set_rtu_directory_base` on the adapter; -1 / absent = off), opens a self-describing window at that base address. No address is compiled in or assigned by this repository. With capacity `C` (the registry's slot count) the window is `16 + 105*C` words (13456 for the default 128, 53776 for the maximum 512):

| Region | Offset | Content |
|---|---|---|
| header | 0 | 16 words: 0 version (1), 1 capacity, 2 readable entity count, 3 quality offset, 4 metadata offset, 5 metadata words (16), 6 name offset, 7 name words (48), 8..11 structural revision (64 bit, high word first), 12 display offset, 13 display words (32), 14 unit offset, 15 unit words (8) |
| quality | 16 | 1 word per slot (`handle-1`): 0 missing, 1 valid, 2 stale, 3 invalid; 0 also for unused and unreadable slots |
| metadata | 16 + C | 16 words per slot: 0 state (1 active), 1 canonical type, 2 `wire<<12 \| word order<<8 \| decimals`, 3 value address, 4 value words, 5 access bits (1 readable, 2 writable by the transport, 4 physically mapped), 6..7 max age ms, 8..11 structural revision, 12 name byte length, 13 display-name byte length, 14 unit byte length, 15 reserved 0 |
| name | 16 + 17*C | 48 words per slot (up to 96 bytes) |
| display name | 16 + 65*C | 32 words per slot (up to 64 bytes) |
| unit | 16 + 97*C | 8 words per slot (up to 16 bytes) |

Strings are the bytes exactly as stored in the registry (UTF-8 is not interpreted), high byte first in each word; the metadata gives the exact byte length and the bytes after it are NUL padding. An entity without a display name or unit has length 0.

Rules: only entities the transport may read are described (an all-zero metadata record is an inactive or unreadable slot, and nothing about it leaks); FC03 and FC04 are served from `gmr_directory_page` calls fenced by ONE structural revision, so a directory change under a request is exception 6 and never a mix of two revisions; a client that needs a consistent view of several requests compares the revision words. Requests may start and end anywhere inside the window (1..125 words) but must stay inside it (exception 2 otherwise). Every write to the window is exception 2. No heartbeat is needed. Pages are structurally consistent only, not a sample snapshot.

**Fail closed on overlap.** The window must never overlap a registry-mapped value. `start()` refuses (`COMM_ERR_LAYOUT`) a window that overlaps the legacy bank or a mapped value, or that runs past 0xFFFF. The same check is repeated for every structural revision that is seen, on a request or on the adapter tick, so a mapped value registered or activated later cannot be shadowed silently: while an overlap exists the whole window answers exception 4 (reads) / 2 (writes), no mapped operation reaches the conflicting words, `rtu_directory_layout_fault` is 1 and `rtu_directory_faults` counts the refused requests; a restart refuses the layout. Reserving the full span against future dynamic activation (#53 configuration manager) is a precondition for enabling dynamic provisioning and is tracked on #71. The MQTT transport ignores the setting.

Not part of the RTU increment: manifest staging and any provisioning (waiting for #53). The MQTT counterpart is described below. The test harness is `hmi/tests/unit/communication/rtu_directory_cases.cpp`.

### MQTT directory (#71)

Same registry, same read-only rules, for the MQTT transport when named operations are enabled (a prefix is configured). Every request has exactly one bounded reply, so the 64 byte reply buffer and the driver are unchanged; the client walks the directory by cursor. Ids follow the named-operation rules (1..12 of `[A-Za-z0-9_-]`, no id = no reply), retained requests are ignored, requests are only taken from the live session, and no heartbeat is needed (the directory is structural, never a value).

| Direction | Topic | Payload |
|---|---|---|
| in | `<prefix>/_dir/page` | `v1;<id>;<after>;<rev>`: the next readable entity after handle `<after>`; `<rev>` 0 only with `<after>` 0 |
| out | `<prefix>/_dir/rows` | `v1;<id>;<rev>;<handle>;<type>;<access>;<quality>;<nlen>;<dlen>;<ulen>;<more>`; handle 0 = no further entity; access 1 readable, 2 writable by the transport |
| in | `<prefix>/_dir/field` | `v1;<id>;<rev>;<handle>;<n\|d\|u\|m>;<offset>`: name, display name, unit or numeric metadata |
| out | `<prefix>/_dir/text` | `v1;<id>;<handle>;<field>;<offset>;<total>;<chunk>`: at most 24 bytes of the string, exactly as stored (a client reassembles by offset); an offset equal to the total is an empty chunk, beyond it `range` |

Errors are `v1;<id>;err;<code>` on the same reply topic: `bad_request` (strict decimal grammar, exact field count), `unknown` (unused or not readable by the transport: nothing leaks), `busy` (the structural revision changed: never a mix of two revisions), `range`, `unavailable`. The subscription plan gains the two exact topics `<prefix>/_dir/page` and `<prefix>/_dir/field` (not a wildcard, so no overlap with `<prefix>/+/set|read`); an entity that happens to be called `_dir` keeps its own `set`/`read`. **Field `m`** is the numeric metadata the RTU directory carries, as one plain string served through the same revision-fenced chunks: `<mapped>;<address>;<words>;<wire>;<order>;<decimals>;<max_age_ms>` (address and words are 0 when the entity is not mapped; wire, order and decimals use the registry enumerations, exactly as RTU metadata words 2..7). With `page` (type, access, quality, string lengths) and the `n`, `d`, `u` fields, MQTT now exposes everything the RTU directory does; parity (type, access, quality, lengths, mapped flag, address, width, wire, order, decimals, TTL, revision) is tested on one registry.

**Client rules.** Use a unique id for every pending request: the reply carries it back and is the only correlation (replies are QoS 0 and may arrive in any order relative to other traffic). Send the revision you want served: `page` continuations and every `field` request name the structural revision they refer to, and a different revision is `busy` (restart the walk from `after` 0 with revision 0). Chunks are byte sequences: a chunk may split a UTF-8 sequence, so decode only after the whole string has been reassembled from its offsets. An empty chunk at offset = total ends the string. Reserving the `_` name prefix in #53 is still wanted so a user entity cannot be confused with a protocol path.

## Next increments

1. The Energy dashboard reads the registry (#51); the old direct bridge to `energy_live_submit` is superseded.
2. Bench acceptance on the device with verified deployment details: RS485 pins and DE polarity, baud/parity, PE11 mode, slave address, gateway write order; Wi-Fi/MQTT: real broker, topics, payload, SUBACK handling and display load.
3. #54 D: directory and manifest after the #53 contract (B, Modbus reads/writes over mapped ranges, and C, MQTT named operations, are described above).

## Staged manifest delivery state machine (#71, not wired)

`communication_manifest_stage.h/.cpp` (private to the communication component, compiled but not connected to any transport, topic or public API) is the transport-independent core of staged manifest delivery. It is **disabled by default and fails closed**: without `configure(true, ...)` and both injected hooks every operation answers `DISABLED`.

- One staging session at a time (`BUSY` otherwise), idle timeout (default 10 s, boundary tested; a clock that goes backwards never expires a session), explicit `abort` and `revoke(principal)`.
- Bounded: at most 2048 bytes in total and 24 bytes per chunk, declared at `begin` with a revision (nonzero, strictly newer than the active floor) and a CRC-32. The floor only moves forward and is **re-checked immediately before the apply is claimed**.
- Chunks must arrive in order. A gap, a partial overlap, an out-of-range chunk and a conflicting duplicate are rejected without changing state; an identical re-delivery of bytes already held is accepted and has no effect.
- `commit` requires completeness and the CRC-32 match. The CRC is integrity only and is **not** authentication.
- Every call carries a nonzero **principal** (the transport owner's id for the authenticated connection/session generation). The principal that began a session is the only one that can feed, commit, abort or apply it, and the injected authorization hook is asked for every step with that principal. This class cannot authenticate anybody: **keep provisioning disabled until the transport owner can enforce a principal** (the existing MQTT client cannot yet).
- Apply is a three-step handoff owned by the serialized configuration owner, never the transport path: `claim_apply()` (re-checks revision and authorization, moves to `APPLYING`), the owner activates the manifest from `job.data` **outside** the state machine (no transport lock, not on the GUI thread; `job.data` stays valid until `finish_apply()`), then `finish_apply()` records the outcome. While `APPLYING` every transport call answers `BUSY`, nothing expires or is overwritten, `configure()` is refused, and a stale job cannot finish a later claim.
- The result is a **consume-once** ACK bound to (principal, session, revision): `take_ack()`. It exists only after a successful apply and is cleared by a new accepted `begin`, by `configure()` and by `revoke()`, so a restarted or failed session with the same id never sees an old success. A revocation during the apply is recorded but never acknowledged (the active floor still advances because the manifest is active). A failed apply leaves the floor unchanged.
- The input is schema/instance configuration bytes only; this class never receives a ledger or a permission.

Still open before this is reachable from a transport: the exact bounded wire format and the MQTT management namespace (reserved, disabled by default, no retained commands), the composition-root wiring of the authorization and apply hooks (#86 manager via the configuration owner), reservation of the complete RTU legacy and directory windows (#53), and hardware-independent end-to-end tests (#76). Tests: `hmi/tests/unit/communication/manifest_stage_cases.cpp`.

## Staged manifest wire framing v1 and body grammar (#71, not wired)

`communication_manifest_wire.h/.cpp` (private, compiled but connected to nothing: no topic is subscribed, the principal is supplied by the caller and nothing here authenticates anyone) frames the requests of the state machine above. The safety policy is: production default is deny (the MQTT client has no verified management identity, so there is no `_mgmt` subscription and RTU provisioning stays disabled); a session id or a CRC is never a principal; an `applied` reply exists only after the configuration owner confirmed a verified, durable activation outside the transport lock.

Requests (suffix under the reserved management namespace; payloads are `;`-separated lowercase ASCII, `v1` first, at most 96 bytes, plain decimal numbers without sign, spaces or leading zeros, no empty or extra field):

| Suffix | Payload |
| --- | --- |
| `begin` | `v1;<session>;<revision>;<total>;<crc32 as 8 lowercase hex>` (total 1..2048) |
| `chunk` | `v1;<session>;<offset>;<data as lowercase hex, 1..24 bytes>` |
| `commit` / `abort` | `v1;<session>` |

Reply (one per request, QoS 0, not retained, at most 64 bytes): `v1;<session>;<step>;ok` or `v1;<session>;<step>;err;<code>`, step `begin|chunk|commit|abort|applied`, code `bad_request|busy|no_session|wrong_session|range|gap|overlap|conflict|incomplete|crc|stale|timeout|unauthorized|disabled|apply_failed|not_ready`. The echoed session is the parsed one; a frame that is not lexically valid is answered with session 0. Malformed input is rejected, never truncated or repaired.

Manifest body (opaque to communication, decoded by configuration against the trusted schema; the schema, field types, limits, permissions and allocation history stay local and are never part of the body): UTF-8, LF-terminated records, at most 2048 bytes.

```
S;<schema_id>;<version>                        one per schema; version decimal >= 1
I;<instance_id>;<label>[;<meta_id>=<value>]... instances belong to the latest S record
```

`schema_id` is dotted `[a-z0-9]+(_[a-z0-9]+)*` segments, `instance_id` and `meta_id` one such segment; a leading underscore is reserved for protocol control names (#95). Label and value are non-empty and may not contain `;`, `=` (values and ids), control characters, CR or NUL; there is no escaping in v1, so anything that would be ambiguous is not representable and is rejected rather than truncated. **The body grammar and its fixtures are syntactic only.** Passing them proves a body is well formed, not that it is acceptable: the configuration manager (#86 via the decoder) additionally requires every trusted schema to be present exactly once (an empty collection is still listed), the required metadata of each schema (the real climate schema, for example, requires `floor`), known schema versions, unique ids and the type and range of each value, and rejects anything else before activation. Those semantic rejections are tested on the configuration side.

Shared fixture `shared/fixtures/communication/v1/manifest_delivery.json` holds the delivery sessions (begin, in-order chunks, commit, owner confirmation or failure, gaps, conflicts, stale revision, busy, wrong CRC), the frame rejections and the valid and invalid body cases. Communication tests it through the real framing (`manifest_wire_cases.cpp`, including that every body, valid or not, is delivered byte for byte); `test_manifest_delivery_fixture.py` checks the fixture against an independent reference grammar, and the configuration decoder is to consume the same body cases with matching synthetic trusted schemas, plus real-climate semantic rejection cases (for example a missing required `floor`) that are not part of this syntactic fixture.

Still open: consumption of the reserved RTU spans by #53 before boot/activation (query below), the MQTT subscription plan entry (only when provisioning is explicitly enabled and a verified management identity exists), and the System Manager wiring of the configuration owner (#53/#73).

### Reserved RTU spans (#71)

`comm_rtu_reserved_spans(mapping, directory_base, registry_capacity, out, out_capacity, &count)` is a pure query of the full configured RTU extents so #53 can reserve them before boot and activation. It returns the legacy bank `[rtu_bank_base, rtu_bank_base + rtu_commit_offset]` (absent while the base is negative) and the directory window `16 + 105*C` words (absent while `directory_base == -1`), always including unused capacity, sorted by address. A span past `0xFFFF`, a malformed bank, or any overlap (even one register) returns `COMM_ERR_LAYOUT` with `count = 0`; a too-small buffer returns `COMM_ERR_RANGE` with the required count and writes nothing. `start()` uses the same function, so an accepted configuration cannot conflict. No production address is assigned; tests use synthetic mappings. Tests: `hmi/tests/unit/communication/rtu_spans_cases.cpp`.

### Staged manifest delivery over MQTT (#71, default disabled)

`CommunicationAdapter` binds the wire framing to its MQTT ingress. Nothing is enabled by default: without an injected `ManifestAuthority` (`communication_manifest_handoff.h`) the topics below are not claimed at all (no reply, no state, the authority is never asked). `start()` additionally requires a management ingress: the MQTT transport with a named prefix, or the RTU transport with a mailbox base (next section); `COMM_ERR_SETTING` otherwise.

| Direction | Topic | Payload |
| --- | --- | --- |
| request | `<prefix>/_mgmt/manifest/{begin,chunk,commit,abort}` | the frames of the wire section above |
| reply | `<prefix>/_mgmt/manifest/reply` | `v1;<session>;<step>;ok` or `;err;<code>` (QoS 0, not retained), taken with `take_mqtt_reply()` |

- The principal is injected and asked for **every** request (`principal(ctx, transport)`); 0 is answered `unauthorized` before any state exists. A session id, a CRC or a topic is never a principal. `authorize(ctx, op, principal)` is asked at every step.
- Retained requests are ignored and counted (`mqtt_retained_ignored`); requests while the broker session is down are dropped; any connection change or `stop()` revokes the delivering principal (staging is dropped; an open apply is recorded, never acknowledged) and fences every earlier claim, so an `applied` or `apply_failed` reply never reaches a later broker session.
- Hand-off to the owner: `claim_manifest()` -> activate outside the adapter (no storage under a transport lock, not on the GUI thread) -> `finish_manifest(status)`. While a claim is open every request is `busy`. `applied` comes only from `finish_manifest(0)`; a failed activation is reported as `apply_failed` and does not advance the floor. `set_manifest_active_revision()` is the monotonic floor owned by configuration. A restart is refused (`COMM_ERR_SETTING`) while a claim is open.
- Communication includes no configuration header: `ManifestJob` carries opaque bytes, revision, session and principal, and the composition root (#53/#73) wires it to the decoder.
- The shared `manifest_delivery.json` sessions and frame rejections run through the real `on_mqtt_message` path with the same expected replies as the wire test. Tests: `hmi/tests/unit/communication/manifest_ingress_cases.cpp`. The RTU ingress is the next section.

### Staged manifest delivery over Modbus RTU: the management mailbox (#22, default disabled)

The HMI is a slave and never originates a frame, so a master delivers a manifest through a request/reply mailbox that carries **exactly the same ManifestWire frames and the same shared fixture** as the MQTT ingress; only the framing differs. One deployment setting (`rtu_mbox` in NVS namespace `comm`, forwarded to `set_rtu_manifest_mailbox_base`; -1 / absent = off, no address is compiled in or assigned by this repository) opens an 83-register span:

| Register | Content |
| --- | --- |
| `base + 0` | opcode: 1 BEGIN, 2 CHUNK, 3 COMMIT, 4 ABORT (the topic suffix of the MQTT ingress) |
| `base + 1..48` | request bytes, ASCII, high byte first, at most 96, NUL padded |
| `base + 49` | request length in bytes, 1..96 |
| `base + 50` | reply length in bytes, 0 = no reply |
| `base + 51..82` | reply bytes, ASCII, high byte first, at most 64, NUL padded |

- **Writes:** exactly one FC16 of `base+0..49` is a request. FC06, a partial or longer write, a write that starts inside the span or runs out of it, and any write to the reply is exception 2 (a write of more than 64 registers is exception 3 at frame level, like everywhere on this transport). A bad opcode, a length outside 1..96 or a non-zero padding byte is exception 3 and changes nothing; nobody is asked for a principal. A correctly shaped but lexically bad frame is the wire's business and is answered with `v1;0;<step>;err;bad_request` in the reply, never with an exception.
- **Reads:** FC03 of any part of `base+50..82` is one coherent snapshot. The request area is write only (exception 2), FC04 is exception 1.
- **Default deny:** without an injected `ManifestAuthority` the span is not claimed at all (its addresses fall through to the mapped path like any unassigned register) and the hooks are never asked. `start()` refuses an authority on the RTU transport without a mailbox base (`COMM_ERR_SETTING`).
- **Authority:** `principal(ctx, COMM_TRANSPORT_MODBUS_RTU)` is asked for **every request and every reply read**; 0 (unauthenticated) is refused, and `authorize()` is asked at every step as on MQTT. Unauthenticated RTU is therefore never trusted for remote writes: the integration must inject a real principal. A reply is for the principal that made the request (or, for `applied`/`apply_failed`, delivered the manifest); any other reader gets exception 2 (`rtu_mailbox_denied`). A new accepted request replaces the previous reply as a whole; `start()`/`stop()` drop it, and `finish_manifest()` after a stop or restart produces no reply (fence). Reading does not consume the reply.
- **Hand-off and ACK** are unchanged: `claim_manifest()` -> activate outside the adapter -> `finish_manifest(status)`; `applied` is placed in the reply only from `finish_manifest(0)`, i.e. after the owner reported a durable activation; while a claim is open every request is `busy`.
- **Fail closed on overlap:** `start()` refuses (`COMM_ERR_LAYOUT`) a span that overlaps the legacy bank, the directory window or a registry-mapped value, or runs past 0xFFFF. The mapped-value check is repeated for every structural revision seen on a request or tick: while an overlap exists the whole span answers exception 4 (reads) / 2 (writes), no mapped operation reaches the conflicting words, `rtu_mailbox_layout_fault` is 1 and `rtu_mailbox_faults` counts the refused requests.
- **Spans query:** `comm_rtu_reserved_spans_v2(mapping, directory_base, registry_capacity, mailbox_base, ...)` adds the mailbox (`COMM_SPAN_RTU_MANIFEST_MAILBOX`, 83 words) to the reserved spans, at most three, sorted by address, with the same overlap and range rules; `comm_rtu_reserved_spans` is unchanged.
- **Counters:** `rtu_mailbox_requests`, `rtu_mailbox_reply_reads`, `rtu_mailbox_denied`, `rtu_mailbox_layout_fault`, `rtu_mailbox_faults`.

Not part of this increment: the composition-root wiring that injects a real principal and connects `claim_manifest()` to the configuration owner (#16/#53), and any physical address or gateway change. The optional NVS key `rtu_mbox` is strictly parsed only for RTU; the C service forwards it through the adapter bridge and start-time checks reject invalid spans. The setting alone does not install an authority or open management ingress. Provisioning stays disabled in standard production and bench builds; the separately gated hardware-test composition is described below. Tests: `hmi/tests/unit/communication/rtu_mailbox_cases.cpp`.

### Temporary isolated hardware-integration policy (#21, #51)

Cryptographic sender identity is deferred until production commissioning.
Only a firmware explicitly built with `CONFIG_HMI_MANIFEST_TEST_MODE` and
`CONFIG_HMI_COMM_ENABLE` can opt in through
`comm_adapter_set_manifest_test_mode(true)`; an ordinary ESP build rejects it.
The development simulator cannot select this mode. Host tests can exercise
the same C bridge. The test policy uses a single synthetic principal and
does not authenticate anyone; restrict it to a dedicated isolated test
bus/broker. The address setting alone never enables it.

The C owner bridge exposes the active revision floor and claim/finish job.
The owner must initialize durable configuration and reserve the configured
spans before calling the test opt-in; apply outside the transport lock and
finish with the actual durable outcome. No production commissioning or
equipment commands. The composition root now boots the isolated owner before graphics, using
the same stored communication settings and reserving every configured RTU
span. Set `CONFIG_HMI_MANIFEST_TEST_BASE` explicitly (-1 means unassigned);
the test owner assigns 32 dynamic field slots, using a separate
`hmi_hwtest/climate_v1` NVS record (4096-byte limit). No real ranges are
assigned by the repository. If owner boot fails, communication refuses to
start. The isolated owner is passed to the UI for dynamic collection queries.

The RTU task and MQTT client task claim and apply after the staged reply;
storage I/O is outside the adapter mutex. The final MQTT reply is sent
only on the originating session, QoS 0, not retained. The driver subscribes
to the four exact manifest request topics only when the owner is ready;
only those topics accept up to 96 bytes (telemetry remains capped at 64).
CI builds a third hwtest variant with the flag enabled but base unassigned;
physical configuration, flash and stack/heap measurements belong to #11.

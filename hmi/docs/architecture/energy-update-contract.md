# Live energy update contract v1 (one MQTT message)

Status: v1 for #104, owner decision 2026-12-10. Read-only telemetry: no command, no credentials, no equipment writes.

Schema: [`shared/schemas/energy_update.v1.schema.json`](../../../shared/schemas/energy_update.v1.schema.json). Fixtures: [`shared/fixtures/energy/update_v1`](../../../shared/fixtures/energy/update_v1). Reference consumer: `tools/energy_update.py`.

The live HMI receives all of its energy values from **one MQTT topic**: every message carries the whole picture. There are no per-signal topics for live telemetry and no separate heartbeat topic. The sign, zero and freshness rules follow the [energy data contract](energy-data-contract.md); this document defines the wire message.

## Message

A single JSON object, contract version `v`:

```json
{
  "v": 1,
  "pv_w": 3200, "grid_w": -1200, "house_w": 2000,
  "l1_a": 12.4, "l2_a": 3.1, "l3_a": 0.0,
  "l1_w": 2800, "l2_w": 700, "l3_w": 0,
  "pv_today_kwh": 18.6, "house_today_kwh": 24.1,
  "vt_kwh": 12345.678, "nt_kwh": 8765.432,
  "battery_w": -1500, "battery_pct": 72.5,
  "consumers": [{"name": "Heat pump", "w": 1200}, {"name": "EV charger", "w": 0}]
}
```

| Key | Meaning | Unit | Range | Decimals |
|---|---|---|---|---|
| `v` | contract version | | exactly the integer `1` | 0 |
| `pv_w` | PV power | W | 0 to 1000000 | 0 |
| `grid_w` | grid power, **positive import, negative export** | W | ±1000000 | 0 |
| `house_w` | house consumption | W | 0 to 1000000 | 0 |
| `l1_a`, `l2_a`, `l3_a` | phase current | A | 0 to 1000 | 1 |
| `l1_w`, `l2_w`, `l3_w` | phase active power, positive import | W | ±1000000 | 0 |
| `pv_today_kwh` | PV energy produced today | kWh | 0 to 1000000 | 3 |
| `house_today_kwh` | house energy used today | kWh | 0 to 1000000 | 3 |
| `vt_kwh` | high tariff (VT) import register | kWh | 0 to 1000000 | 3 |
| `nt_kwh` | low tariff (NT) import register | kWh | 0 to 1000000 | 3 |
| `battery_w` | battery power, **positive discharge, negative charge** | W | ±1000000 | 0 |
| `battery_pct` | battery state of charge | % | 0 to 100 | 1 |
| `consumers` | monitored loads, see below | | at most 8 | |

Only `v` is required. Every other key is optional.

- **Day counters** are for the current local day. The panel does not compute them; the producer resets them at midnight (for example a daily utility meter).
- **Tariff registers** are the meter's import readings as they are, not daily values.
- **Consumers** are `{"name", "w"}` objects. A name is 1 to 20 printable ASCII characters and unique in the list; `w` is an integer from 0 to 1000000 or `null`. They must be non-overlapping parts of the measured house consumption, on the same measurement boundary; the producer is responsible for that. A residual entry is named exactly `Other`, and the panel keeps it last.

## Consumer rules

Each value reaches one of the states of the energy data contract. **Zero is valid**, and missing, stale and invalid are never shown as zero.

| State | When |
|---|---|
| `valid` | a plain decimal number within the range, with no more decimals than allowed |
| `missing` | the key is absent or `null`, or no message has arrived since start |
| `invalid` | wrong type (string, boolean, array, object), out of range, too many decimals (trailing zeros count: `7.10` has two), exponent notation (`1e3`); or the whole message was rejected |
| `stale` | the latest message arrived longer ago than the source timeout and the value is not missing |

Values are never rounded or clamped: `3200.0` for an integer field is invalid. `-0` is a valid zero.

**Whole-message rejection.** A message is rejected, and every value becomes `invalid` (not the previous values), when the payload:

- is larger than 2048 bytes, or is not UTF-8 (a byte order mark is not allowed);
- is not exactly one JSON object (trailing data, an array, a syntax error, `NaN` or `Infinity`);
- nests arrays and objects deeper than eight levels, counting the message object as the first;
- has a duplicate key anywhere, including inside a consumer;
- has no `v`, or `v` is not the integer `1` (`1.0` and `"1"` are rejected);
- has a key that is not in the table above. An unknown key means the producer is out of contract; adding a field needs a new contract version.

**Consumers.** If `consumers` is not a list, has more than eight entries, or any entry is not an object with exactly `name` and `w` and a valid unique name, the whole list is `invalid`; the other values stay as they are. A bad `w` only makes that entry `invalid`, and `null` makes it `missing`.

**Freshness.** A message's arrival time is its sample time. The producer sends no timestamps, so the panel does not depend on its clock. The source timeout is configured on the panel (1000 to 600000 ms, default 30000). A message as old as the timeout is still fresh; after that every value that is not missing turns `stale` until the next message arrives. A rejected message also proves the source alive and turns stale in the same way. There is no latching: the first accepted message restores everything.

**Transport.** The topic is an exact topic, without wildcards. Messages must be published **non-retained**; the panel ignores retained messages, so an old value is never replayed after a restart. Publish the whole message at a fixed interval well below the timeout (5 s is recommended), also when nothing changed, and include every value you have. A reading that is unavailable is sent as `null`, never as an old value or zero.

## Home Assistant example

A time-pattern automation that publishes the message every 5 seconds. The entity IDs are placeholders: replace them, convert each source to the sign convention above, and drop the keys you do not have. Integer fields use `| round(0) | int`; fields with decimals use `| round(n)` with the allowed number of decimals.

```yaml
alias: HMI energy update
mode: single
triggers:
  - trigger: time_pattern
    seconds: "/5"
actions:
  - action: mqtt.publish
    data:
      topic: home/hmi/energy
      retain: false
      payload: >-
        {%- macro num(entity, digits) -%}
          {%- if has_value(entity) -%}
            {%- if digits == 0 -%}{{ states(entity) | float | round(0) | int }}
            {%- else -%}{{ states(entity) | float | round(digits) }}{%- endif -%}
          {%- else -%}null{%- endif -%}
        {%- endmacro -%}
        {"v":1,
        "pv_w":{{ num('sensor.pv_power', 0) }},
        "grid_w":{{ num('sensor.grid_power', 0) }},
        "house_w":{{ num('sensor.house_power', 0) }},
        "l1_a":{{ num('sensor.l1_current', 1) }},
        "l2_a":{{ num('sensor.l2_current', 1) }},
        "l3_a":{{ num('sensor.l3_current', 1) }},
        "l1_w":{{ num('sensor.l1_power', 0) }},
        "l2_w":{{ num('sensor.l2_power', 0) }},
        "l3_w":{{ num('sensor.l3_power', 0) }},
        "pv_today_kwh":{{ num('sensor.pv_energy_today', 3) }},
        "house_today_kwh":{{ num('sensor.house_energy_today', 3) }},
        "vt_kwh":{{ num('sensor.import_high_tariff', 3) }},
        "nt_kwh":{{ num('sensor.import_low_tariff', 3) }},
        "battery_w":{{ num('sensor.battery_power', 0) }},
        "battery_pct":{{ num('sensor.battery_charge', 1) }},
        "consumers":[
        {"name":"Heat pump","w":{{ num('sensor.heat_pump_power', 0) }}},
        {"name":"EV charger","w":{{ num('sensor.ev_charger_power', 0) }}}]}
```

Day counters from a cumulative energy sensor:

```yaml
utility_meter:
  pv_energy_today:
    source: sensor.pv_energy_total
    cycle: daily
  house_energy_today:
    source: sensor.house_energy_total
    cycle: daily
```

A source that can report small negative noise for a value that is never negative (for example PV at night) is sent as is and shown as invalid; if the producer decides such noise means zero, it converts it before publishing. Check the published message once with the reference consumer:

```powershell
python -c "import sys; sys.path.insert(0, 'tools'); import energy_update as e; print(e.message_errors(open('message.json', 'rb').read()) or 'accepted')"
```

## Sharing fixtures

Each fixture holds the payload (`payload` as text, `payload_hex` for bytes that are not UTF-8, or `null` when nothing arrived), how long ago it arrived (`age_ms`), the timeout (`timeout_ms`) and the `expect`ed result: `message` (`accepted`, `rejected` or `none`), every field's state and value, and the consumers. The firmware consumer must reach every `expect` from the same files before it is accepted. Do not edit an `expect` to make a consumer pass; change the contract first.

```powershell
python -m unittest discover -s hmi/tests/unit -p test_energy_update_contract.py -v
python tools/energy_update.py
```

## Firmware wiring

The firmware parser (`communication_energy_update.h`) runs the same fixtures (`test_energy_update_c.py`). In the live firmware the operator enters the topic in **Settings → Sensors → Energy topic** (live configuration record `HLC3`, key `t_energy`). The MQTT transport subscribes to that one topic only and reports every mapped field of a message as one registry batch with one receive time. Every non-retained message on the topic counts as the source heartbeat, so the values turn stale when no message arrives within the source timeout. A rejected message marks every field invalid. The fields map to production signals (and GMR entities) in this order:

| Field | Signal | Unit |
|---|---|---|
| `pv_w`, `grid_w`, `house_w` | `pv_power`, `grid_power`, `house_power` | W |
| `l1_a`..`l3_a` | `l1_current`..`l3_current` | A |
| `l1_w`..`l3_w` | `l1_power`..`l3_power` | W |
| `pv_today_kwh`, `house_today_kwh` | `pv_today_energy`, `house_today_energy` | kWh |
| `vt_kwh`, `nt_kwh` | `tariff_high_energy`, `tariff_low_energy` | kWh |
| `battery_w`, `battery_pct` | `battery_power`, `battery_soc` | W, % |

`consumers` fills eight fixed registry slots after the mapping (GMR handles 16..31): `energy.consumer_<k>_name` (text) and `energy.consumer_<k>_power` (W), `k` = 1..8 in list order, written in the same batch. A slot the message does not fill is missing; an invalid list, or a rejected message, makes every slot invalid; a timeout or disconnect makes them stale. Only the transport writes them (a named MQTT `set` is denied). The Energy view shows the list in its CONSUMERS card, largest first with `Other` last; a stale or invalid list is not shown in part, the card says `Consumer data stale` or `Consumer data invalid` instead. The share bars and the house ring segments stay off for live data: they need the consumer boundaries to be verified on site, which the panel cannot check.

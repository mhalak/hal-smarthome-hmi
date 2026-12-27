# Cabinet JSON v1

A Cabinet update takes one UTF-8 JSON file. Its file name is arbitrary.
The contents replace the entire snapshot. An omitted circuit is removed.
Do not include credentials. No header, spreadsheet, generated C file or
additional asset list is required for a USB update.

- [JSON Schema, Draft 2020-12](../../../shared/schemas/cabinet.v1.schema.json)
- [Complete synthetic example](../../../shared/fixtures/cabinet/v1/example.json)
- [Update and recovery guide](../runbooks/electrical_cabinet_bench.md)

## Minimal example

```json
{
  "schema": "cabinet",
  "version": 1,
  "export_date": "2026-01-15",
  "confirmed_only": true,
  "read_only": true,
  "circuits": [
    {"relay": "R51", "slave": 7, "output": 1, "address": "S7/O1",
     "name": "Study shutter", "type": "M", "output_rows": [2]}
  ],
  "inputs": []
}
```

## Row rules

Each array element is an object. Use only the fields listed for its group.
Properties are case-sensitive. Omit an unknown value. Do not send null,
empty strings, placeholders such as `"?"`, or strings in place of booleans
and numbers. `false` means a confirmed negative. Zero is a valid power or
duration. The display language comes from the source labels.

| Record | Required fields and relationships |
| --- | --- |
| All circuits | `output_rows` and a breaker or the full output tuple. Supply `name` except for spare and address-only records. |
| Modbus output | Supply `slave`, `output` and `address` together. Add `relay` when a relay exists. An output without a relay can represent a signal. |
| Address only | Supply `scope` = `address_only`, `relay`, the full output tuple and `output_rows`. Optional fields are `search`, `note`, `warning`, `issue` and `gateway_entity`. |
| Direct branch | Supply `breaker` and `output_rows` with a name or `spare` = true. No Modbus tuple is needed. |
| Spare | Use `spare` = true with an output tuple or a breaker. Omit `relay`, `icon` and `scope`. |
| Input | Supply `input_row`, `slave`, `input`, `address` and `name`. Omit `relays` if no links are documented. |
| Protection | `fid`, `phase` and `rated_a` each require `breaker`. A false applicability flag excludes its corresponding ID. Do not supply contradictory RCD, phase, applicability or rating values for a shared breaker. |
| Meter | Any of `meter_id`, `meter_display`, `meter_terminals` or `meter_terminal_7_present` requires `metered` = true. Do not describe terminal 7 when explicitly absent. |

## Document fields

| Field | Requirement | JSON value | Meaning |
| --- | --- | --- | --- |
| `schema` | Required | `cabinet` | Inventory kind. |
| `version` | Required | `1` | Format version. Change only with a new contract. |
| `export_date` | Required | string `^[0-9]{4}-[0-9]{2}-[0-9]{2}$` | Snapshot date displayed in the footer. |
| `source` | Optional | string ≤ 120 | Human-readable source sheet or system. Metadata only. |
| `source_modified_utc` | Optional | string ≤ 40 | Source modification time in UTC, including seconds and optional fractional seconds. Metadata only. |
| `confirmed_only` | Required | `true` | Only documented assignments. Omit unknown identifiers. |
| `read_only` | Required | `true` | Inventory and labels only. Never creates a command. |
| `circuits` | Required | array 1–1024 | Output and breaker records. A complete replacement snapshot. |
| `inputs` | Required | array 0–1024 | Input records. Supply an empty array when there are none. |

## Fields shared by circuits and inputs

| Field | Requirement | JSON value | Meaning |
| --- | --- | --- | --- |
| `name` | See row rules | string ≤ 128 | Display name in the list and details. Use English for the English dashboard. |
| `floor` | Optional | string ≤ 64 | Floor label used in the location. |
| `room` | Optional | string ≤ 64 | Room label used for filtering, location and search. |
| `type` | Optional | string `^[A-Z][A-Z0-9_]*$` | Source category code. L enables Lighting, M enables Motors, S is used for metered sockets, D and other uppercase codes are preserved. |
| `icon` | Optional | `light`, `blind`, `window`, `socket`, `pump`, `valve`, `generic` | Explicit pictogram. Overrides the language-based fallback, without changing type or wiring. |
| `wall` | Optional | string ≤ 32 | Source wall reference, displayed as supplied. |
| `direction` | Optional | string ≤ 40 | Direction label such as up or down. Descriptive only. |
| `entity` | Optional | string ≤ 180 | Source entity reference for the popup and search. No lookup or control. |
| `gateway_entity` | Optional | string ≤ 256 | Exact case-sensitive gateway name for readback. Unique across this snapshot. No leading or trailing whitespace. Use only on addressed relays and inputs without warnings or spare status. |
| `code` | Optional | string ≤ 48 | Local equipment or switch code. |
| `label` | Optional | string ≤ 90 | Extra label printed on the equipment. |
| `warning` | Optional | string ≤ 512 | Warning shown in red and included in the warning count. |
| `note` | Optional | string ≤ 512 | Information or mapping note, displayed separately from warnings. |
| `issue` | Optional | integer 1–2147483647 | Source issue number for the Issues filter. |
| `search` | Optional | string ≤ 512 | Additional plain-text search aliases. Standard terms are generated automatically. |

## Circuit fields

| Field | Requirement | JSON value | Meaning |
| --- | --- | --- | --- |
| `output_rows` | Required | array 1–24 | Source worksheet row numbers for this record. |
| `relay` | See row rules | string `^R[1-9][0-9]*$` | Relay identifier, unique across the snapshot. |
| `slave` | See row rules | integer 1–247 | Modbus module number used in the address. |
| `output` | See row rules | integer 1–65535 | One-based output number on the module. |
| `address` | See row rules | string `^S[1-9][0-9]*/O[1-9][0-9]*$` | Exact output address S{slave}/O{output}, without leading zeros. |
| `scope` | See row rules | `address_only` | Only the relay address is known. Omit load and protection data. |
| `spare` | Optional | boolean | Explicit spare output or spare breaker. |
| `power_supply` | Optional | object | Supply between protection and the relay or load. Optional `id` identifies a physical supply and `voltage_v` is an integer from 1 to 1000. Use `{}` for a supply with unknown rating. Omit the object when undocumented. |
| `phase` | Optional | `L1`, `L2`, `L3`, `L1/L2/L3` | Documented phase of a breaker. Omit when unknown. |
| `fid` | Optional | string `^F[1-9][0-9]*$` | RCD identifier associated with the breaker. |
| `breaker` | See row rules | string `^B[1-9][0-9]*(\.[0-9]+)?$` | Breaker identifier. One breaker can serve multiple relays. |
| `rated_a` | Optional | integer 1–2147483647 | Breaker rating in amperes. |
| `fid_applicable` | Optional | boolean | False hides the RCD. Omission with no ID shows a question mark on a relay. |
| `breaker_applicable` | Optional | boolean | False hides the breaker. Omission with no ID shows a question mark on a relay. |
| `legacy_breaker` | Optional | string ≤ 48 | Historical breaker reference, never treated as current wiring. |
| `power_w` | Optional | integer 0–2147483647 | Rated load power in watts, including zero. Not a live reading. |
| `travel_s` | Optional | integer 0–2147483647 | Full travel time in seconds, including zero. |
| `interlock` | Optional | string ≤ 96 | Group label for paired outputs. No interlock is executed. |
| `mode` | Optional | string ≤ 40 | Actuation mode label such as pulse. No command is executed. |
| `ups` | Optional | boolean | Whether the circuit is backed by a UPS. |
| `metered` | Optional | boolean | Whether metering is confirmed. Omit when unknown. |
| `meter_id` | Optional | string ≤ 24 | Meter label in the graph. Falls back to the first display line or Meter. |
| `meter_display` | Optional | array 1–12 | Ordered text lines from the meter display. |
| `meter_terminals` | Optional | object | Object keyed by terminal number as a string, with a description for each. |
| `meter_terminal_7_present` | Optional | boolean | Whether terminal 7 exists. |

## Input fields

| Field | Requirement | JSON value | Meaning |
| --- | --- | --- | --- |
| `input_row` | Required | integer 1–2147483647 | Source worksheet row for the input. |
| `slave` | Required | integer 1–247 | Modbus module number used in the address. |
| `input` | Required | integer 1–65535 | One-based input number on the module. |
| `address` | Required | string `^S[1-9][0-9]*/I[1-9][0-9]*$` | Exact input address S{slave}/I{input}, without leading zeros. |
| `relays` | Optional | array 1–64 | Unique linked relay IDs. Each must exist in circuits. Omit if unknown. |
| `previous_address` | Optional | string `^S[1-9][0-9]*/I[1-9][0-9]*$` | Historical input address. Never used as the current address. |

## Gateway names

Keep the original `entity` reference, which can identify a Home Assistant automation target.
For instance an input may have `"entity": "light.study"` and `"gateway_entity": "S7I1"`.
An output may use `"gateway_entity": "Study_Shutter_Up"`. Never derive a physical
register or write permission from this field. Omit it for unresolved rows.

The controller-side tools consume this metadata from the JSON. The panel packer
validates it and keeps CBI1/CBI2 unchanged. The v1 MQTT and Modbus view still
carries numeric relay IDs. The controller resolves those IDs to names from the
same snapshot. Input names are catalog metadata only in v1. Changing only a
gateway name requires updating the controller's routes. It does not change the
panel's inventory checksum or grant access to manual commands.

## Validation beyond the schema

Run the importer after schema validation. JSON Schema alone cannot verify
links between rows, address arithmetic, encoded size or duplicate JSON keys.

- The file is at most 2 MiB. UTF-8 with or without a BOM is accepted. Reject
  duplicate keys, non-finite numbers, unknown fields and non-integer numeric
  tokens. All text is printable, nonblank, at most 512 UTF-8 bytes and within
  the character limit of its field. Use ISO dates and UTC timestamps ending
  in `Z`. The two arrays together may contain at most 1024 records.
- Module and channel numbers start at one. Use exactly `S7/O1` or `S7/I1`
  for module 7, channel 1. Each address is unique. An output ID is the first
  available value of `relay`, `breaker` and `address` in that order. An input
  uses its address. All record IDs must be unique. For instance two distinct
  relay IDs may use the same breaker. Each linked ID must be an existing
  relay. Link lists contain distinct IDs. Source row numbers are positive,
  distinct integers within each list. Display lines and terminal values are
  strings of up to 40 characters. Terminal keys are decimal strings 1–999.
- Missing phase and applicable protection IDs reserve grey placeholders. A false applicability flag hides its component. Only documented identifiers participate in branch filtering. Signal-only rows omit power stages.
- On a relay or breaker output, `power_supply` accepts an optional `id` of 1–16 characters (an ASCII letter or digit followed by letters, digits, periods, underscores or hyphens). A shared ID requires consistent upstream IDs and voltage. `voltage_v` is the nominal integer output in volts. Voltage alone never identifies a supply. For example, `"power_supply": {"id":"PS1","voltage_v":12}` adds a supply before the relay or load. This object cannot be attached to a signal input or an address-only record.
- The joined location is limited to 130 UTF-8 bytes and generated search text
  to 2047 UTF-8 bytes per record. The packed inventory, including header,
  must fit 262144 bytes. Standard search values include IDs, addresses, text,
  details and linked relays. The importer adds the optional aliases.
- Only a supplied `warning` produces a red warning. `issue` and `note` are
  independent. Dropping a warning is not evidence that an issue was resolved.
- The USB importer compares panel IDs and addresses in both CBI1 and CBI2.
  It prompts before removing warnings or IDs, moving IDs, reusing an address
  for a different ID or importing an earlier `export_date`. The date has day
  precision. Within a day the same mapping checks apply. The selected slot's
  generation governs recovery. This comparison cannot verify source ownership
  or changes to gateway metadata omitted from the packed catalog.
  Review the comparison before replacing the snapshot. No live measurements,
  actions, relay commands or automation bindings are inferred from any field.

## Versioning

Version 1 accepts the documented properties, including the optional `phase`,
`icon` and `meter_id`. Keep producer and consumer on the same schema.
Use a new version for changes to required fields, types or interpretation.
The USB packer keeps the original `CBI1` layout when no supply object is present. With a supply it emits `CBI2`, adding supply ID and voltage text after the details for every record, before links. An absent supply has two empty strings. A supply with unknown voltage uses `?`. Install a reader with `CBI2` support before importing those snapshots. Both layouts can coexist in the two slots. An older reader cannot display the new layout.

The source export date is descriptive. Slot ordering uses a generation counter,
so a corrected export from the same day can replace the prior snapshot.

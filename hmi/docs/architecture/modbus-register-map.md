# HMI Modbus register map v1

The [address ledger](../../../shared/config/hmi_modbus_register_map.v1.json) owns the planning ranges for one panel. It is independent of panel slave ID, page order, GMR handles and remote device addresses. It does not configure a bus, enable writes or change MQTT. Leave all installation settings unassigned until commissioned.

All addresses are **decimal, zero-based PDU word addresses**, inclusive at both ends. Each register holds 16 bits, most significant byte first. U32 and S32 use the high word first. Signed values use two's complement. The engineering value is the raw integer divided by 10 to the power of `decimals` (default zero). Never add a 4xxxx prefix to a PDU address. FC03 means the controller reads the panel. FC16 means the controller writes a complete block to the panel. Blocks are independent operations. A 1000-word reservation is neither a transfer size nor an allocation of 1000 GMR entries.

## Ownership

| Page ID | Owner | Inclusive reservation | Defined or proposed groups |
|---:|---|---|---|
| 0 | HMI services | 0–999 | 0–5 panel status, 100–107 panel UTC, 900–949 manifest request, 950–982 reply |
| 1 | Energy | 1000–1999 | 1000–1029 legacy bank or 1000–1121 optional v2 |
| 2 | Cabinet | 2000–2999 | 2000–2019 view, 2020–2039 feedback |
| 3 | Water | 3000–3999 | 3000–3017 meter and valve, 3100–3126 filters, 3200–3216 softener |
| 4 | Heating | 4000–4999 | 4000–4014 heat pump summary |
| 5 | VRF | 5000–5999 | 5000–5012 VRF summary |
| 6 | Diagnostics | 6000–6999 | 6000–6020 panel communication counters |

The HMI and Cabinet ranges are reserved by design. The other page positions are initial proposals. Unlisted words in a block are reserved exclusively for that owner and have no read or write semantics. In particular **2040–2999 are the 960 expansion words for Cabinet**. Disabling a page retains its block. ID 0 in `hmi.active_page` means no active dashboard, including sleep. The panel owns that field. Settings are a panel overlay. Keep page IDs stable across build options. The UI registration list in [product_ui.c](../../firmware/components/application/gui_framework/product_ui.c) defines the dashboard inventory.

The JSON lists each field at its first word. `existing_layout` reuses an existing relative contract with a proposed absolute placement, `specified` describes the Cabinet and panel UTC designs and `proposal` marks new wire fields for review. These states do not imply firmware support. Only use complete payloads accepted by the installed firmware. Site verification and runtime overlap checks remain mandatory.

## Dashboard contracts

- **HMI.** Read status with FC03. The panel heartbeat reports UI liveness only. The optional [manifest mailbox](communication-adapter.md) retains its separate authority checks and remains disabled by default. Write all 50 request words in one FC16. Read the response with FC03. Both byte arrays use the high byte first and zero padding. The mailbox is independent of dashboard telemetry.
- **Energy.** Place the [original mapping](../../../shared/config/communication_signal_mapping.v1.json) at the planned base 1000 without changing its offsets, units, validity bits, signedness or scaling. Keep the sequence, source heartbeat and commit rules from the [communication adapter](communication-adapter.md). FC16 for the whole 30-word bank is preferred. The existing ordered FC06/FC16 mechanism still applies to that bank. The deployed `bank_base` remains unset in the shared configuration.
- **Water, Heating and VRF.** Each proposed summary, filter or softener block is one complete FC16 snapshot. A nonzero opening sequence must match the closing sequence. Apply the existing 16-bit sequence ordering separately per group. Bit `validity_bit` in that group's mask is 1 only for a valid observation. Unused bits are zero. Clear invalid values and ignore their payload. Reject out-of-range or unrepresentable values without narrowing. Treat missing data, loss of feed and expired snapshots as unknown. Use a 30 s freshness limit for these proposed groups. Metadata, history and per-unit extensions can be added later within the owner's block. A setpoint here is an observed value. Relay feedback and physical valve position are distinct. No field grants permission to operate a valve or any other load.
- **Diagnostics.** Read communication counters and source status from the HMI. The values use [comm_diagnostics_t](../../firmware/components/communication/include/communication_types.h). Treat counters as unsigned, resetting on restart. The GMR directory remains separate.
- **Cabinet.** The panel implements the view and feedback blocks below. The register plan remains independent of commissioning. Read the 20-word view with FC03 and return all 20 feedback words with one FC16. The adapter rejects FC06 and partial feedback. Telemetry cannot actuate an output.

### Panel UTC v1

The live RTU panel accepts an optional unicast FC16 at **100** with exactly
eight words. This works with either Energy layout. An existing registry
mapping anywhere in 100–107 blocks live RTU startup. The controller sends a
fresh sample when UTC becomes reliable, after reconnecting and every 30 s
while synchronized. Skip the write when time is unknown. A controller
without this feature can continue sending dashboard data independently.

| Word | Meaning | Example |
|---|---|---:|
| 100 | Format version, exactly 1 | 1 |
| 101 | Sequence, 1 through 65535, wrapping to 1 | 23 |
| 102 | Controller has synchronized UTC, exactly 1 | 1 |
| 103–104 | Unsigned Unix seconds at sampling, high word first | 27447, 38208 |
| 105 | Fraction of the second in milliseconds, 0 through 999 | 125 |
| 106 | Sample age at send in milliseconds, 0 through 2000 | 0 |
| 107 | Same sequence as word 101 | 23 |

The [shared vector](../../../shared/fixtures/communication/v1/panel_utc.json)
represents 1 January 2027 at 12:00:00.125 UTC. Compute the sample age with
a monotonic clock. The receiver adds it once. Bus transit time remains
unmeasured. Both the sample and the adjusted value must fall in 2024–2099.

The panel starts with no UTC after boot. The first valid sample establishes
the clock. Subsequent timestamps must advance. Use forward sequence
distances 1–32767 modulo 65536. After 90 s without an accepted time write,
the controller can restart the sequence. A small negative correction holds
the display for up to 2 s. A difference exceeding 2 s in either direction
requires two advancing samples 1–90 s apart that agree within 2 s after
accounting for elapsed time. The old clock runs until confirmation.
An address or write shape mismatch returns exception 2. Invalid values,
replays and unconfirmed jumps return exception 3. Send a newly sampled
timestamp with a new sequence on the next cycle. An echo acknowledges
only the accepted time write.

The header displays Zagreb time. Energy history takes one UTC anchor per
boot. Later corrections leave recorded slots in place. During a link outage
both clocks advance using local uptime. This input never sets the OS clock,
refreshes any dashboard, increments a heartbeat or enables commands.
The controller is responsible for a trustworthy initial sample. A sequence
and CRC cannot verify the sender or detect stale data across a cold boot.

### Energy RTU v2

The [alternate layout](../../../shared/config/energy_rtu.v2.json) is opt-in.
It replaces the legacy Energy bank on a commissioned RTU endpoint. The JSON
source remains Energy v1. The default 30-word bank and live MQTT profile are
unchanged. Check controller support before selecting `rtu_energy_v=2` and
`rtu_base=1000`. Keep the device address and serial settings site-specific.
The controller must send one FC16 with all 122 registers (253 bytes including
slave address and CRC). No FC06, split writes or automatic format detection.
The reserved span includes every consumer slot.

| Word offset | Contents |
|---|---|
| 0–28 | Same sequence, source heartbeat, valid mask and 15 readings as v1. |
| 29 | Invalid mask in the same bit order as the valid mask. Both masks reserve bit 15. Each field is valid, invalid or missing (both bits clear). Zero-fill a nonvalid field. |
| 30 | `0xE200 + count` for 0–8 consumers, `0xE2FE` for missing, `0xE2FF` for invalid. |
| 31–32 | Four high power nibbles per word, slot 0 first in bits 15–12 of word 31. |
| 33–120 | Eight slots of 11 words each, starting at `33 + 11*k` for zero-based slot k. First 10 words contain a unique 1–20 byte printable ASCII name, high byte first, right padded with zero bytes. Last word holds the low 16 power bits. |
| 121 | Same nonzero sequence as offset 0. |

Power is an unsigned 20-bit value in watts. Values 0–1,000,000 are valid,
`0xFFFFF` means missing and `0xFFFFE` means invalid. Clear unused slots,
including their high nibbles. Reject malformed frames as a whole. A complete
valid frame publishes all 15 readings and eight name/power pairs in one GMR
generation. A shorter list clears the previous tail. The panel computes age
from receive time. The controller must withhold expired source data.

Advance the nonzero 16-bit sequence using serial ordering. Duplicate or old
sequences, mismatched ends and bad fields return exception 3. A refused GMR
batch returns exception 4 and may be retried with the same sequence. Only a
successful batch can advance the heartbeat. A repeated heartbeat cannot
extend the deadline. After expiry use a fresh heartbeat and a complete
snapshot. The sequence may then restart.

### Cabinet details

The [Cabinet GMR owner](../../firmware/components/gmr/include/gmr_cabinet.h) binds 32 typed fields at boot. The GUI publishes the active page, popup and visible rows using the panel monotonic clock. The controller may check the two-word header with FC03 at 2000 before reading the whole block. While scrolling the panel clears the recycled row IDs and restores the settled view. Switching pages, hiding the page or switching off the display clears activity. Wake waits for a new GUI publication.

The RTU writer requires a live source heartbeat in the existing telemetry bank, at the configured bank base plus one. Read the current view again after reconnect. The panel refuses a duplicate, a late response from a previous view or session, a malformed mask, an inconsistent duplicate relay or a reply for a tick that the panel did not publish. Read effective states through `gmr_cabinet_sample` so per-slot ages apply even when no new frame arrives. The generic mapped and named paths have no write permission for these fields. No MQTT view publisher, gateway scheduler or relay command binding is installed by these blocks.

The [portable fixture](../../../shared/fixtures/cabinet/gmr_v1.json) covers a selected relay repeated in row 3. Use `test_cabinet_gmr.py` for field and expiry checks, `test_communication_adapter.py` for real RTU frames and the Cabinet preview in `hmi/preview/render.py` for the GUI publication contract.

| Addresses | Meaning |
|---|---|
| 2000, 2001 | Version 1 and flags. Bit 0 active, bit 1 expanded, bit 2 relay popup. Other bits zero. |
| 2002–2009 | U32 session, view revision, relay map ID and monotonic panel tick in ms. |
| 2010 | S0 selected relay, with popup priority. Zero for no selection. |
| 2011–2019 | S1 to S9 visible rows from the top, including a partial row. Zero keeps an empty or non-relay row in position. |
| 2020–2027 | Echo the four validated U32 view values in order. |
| 2028, 2029 | ON mask, VALID mask. Bit i corresponds to Si, with bits 10–15 zero. |
| 2030–2039 | Upper bound on sample age in ms at dispatch, one U16 per position. 65535 means unknown. |

Use the numeric suffix of a unique Rn in 1–65535. Treat unsupported IDs as unmapped, never truncate them. The controller resolves bus ownership. Compute the proposed map ID as CRC-32/ISO-HDLC over supported relays sorted by numeric ID. Use ASCII `Rn,slave,output` and one LF per row, decimal numbers without leading zeros, and 0,0 for missing addresses. Invalidate routing cache on a route change. Validate mapping and route independently.

Start a new nonzero session on reboot, reconnect, inventory replacement or before timer or revision wrap. Change revision on page, filter, selection or row changes. Clear invalidated results immediately. Publish a settled scroll within 250 ms, popup and exit immediately, and refresh the view tick at least every 500 ms while active. The controller stops extra reads on exit or after 3 s without new ticks. Target 1 s for focus and 2 s for other rows, coalescing shared reads. The same relay in S0 and a row uses one observation.

Only accept a matching active session, revision and map, with a previously published tick for that revision newer than the last accepted response and less than 5 s old. Reject inconsistent duplicates and malformed masks before one atomic update. Missing sample or empty slot means both bits clear and age 65535. For a valid bit the age is 0–4999 ms. Include any inter-controller delay in source age. On the panel, add elapsed time since the echoed tick using wide arithmetic. At 5000 ms, or immediately on source loss, show unknown. A delayed response must never light a replacement row. An optimistic MQTT update does not count as a fresh output read. Use the same logical fields for MQTT with a complete view and feedback per panel.

### Cabinet over MQTT

On MQTT panels the view goes to `hmi/<client-id>/cabinet/v1/view`. Return feedback to `hmi/<client-id>/cabinet/v1/feedback`. Use a unique client ID consisting of one topic component. Restrict publish permissions to the respective sender and subscribe permissions to its counterpart. Use QoS 0 and retain false in both directions. Each payload contains exactly 40 binary bytes, the corresponding register block in increasing order with high byte first (`struct.pack(">20H", *words)`). Publish only new active ticks and one inactive transition. The controller must let interest lapse after 3 seconds without a new view even when the last transition was lost.

The feedback subscription is independent of Energy, manual commands and their acknowledgments. Feedback requires an existing live telemetry heartbeat and cannot renew it. A red board LED and green relay LED indicate one confirmed ON output. Both dark with a clock means unknown. Both dark without a clock means confirmed OFF. Rows show a green or dark dot only for valid readings. Neither indicator measures contact position, load voltage or current.

## Other address space

| Words | Design use |
|---|---|
| 7000–9999 | Three future dashboard blocks, each 1000 words |
| 10000–14223 | Optional shared Heating and VRF zone ledger, 128 **field** slots at stride 33, including tombstones |
| 14224–14999 | Unassigned |
| 15000–28455 | Example read-only GMR directory at capacity 128, FC03 or FC04 |
| 28456–65535 | Unassigned at that capacity |

[Climate zones](climate-gmr-consumer.md) share temperature, humidity, observed setpoint and valve feedback. The [ledger](gmr-address-ledger.md) assigns each field at `10000 + slot * 33`. Look up actual slot identities in the active manifest. Do not derive slots from row or room order. Reserving 128 field slots does not guarantee room for 32 zones alongside other GMR users. Check total handle capacity, including tombstones, before enabling an inventory.

The directory uses `16 + 105 * C` words at actual registry capacity C. Recalculate its end and all overlaps on capacity changes. At C = 256 it would end at 41895. At C = 512 it cannot start at 15000. Relocate or disable it before commissioning that configuration. These technical windows are optional. No dashboard may claim them implicitly.

## Maintaining the map

Update the ledger first. Preserve released field offsets and use each owner's own reserve before allocating new blocks. Record address, type, direction, unit, decimals, validity and meaning. Never repurpose an existing field without a version change. Update this summary and run the cross-check from the repository root.

~~~sh
python -m unittest discover -s hmi/tests/unit -p test_hmi_modbus_register_map.py -v
~~~

Before deployment compare the full spans against actual settings, dynamic ranges, GMR capacity, mailbox and directory. This design check runs offline. It cannot verify live settings.

## Offline Energy comparison

To inspect the 30 relative words for a raw [Energy v1](energy-update-contract.md)
JSON payload saved in a file, run this from the repository root.

```sh
python tools/energy_modbus.py sample.json --age-ms 0 --timeout-ms 30000 --sequence 1 --heartbeat 1
python tools/energy_modbus.py sample.json --age-ms 0 --timeout-ms 30000 --sequence 1 --heartbeat 1 --version 2
```

The example counters and age apply only to a new synthetic sample. The tool
performs no transport I/O. It emits neither a slave ID nor a register address.
Provide the actual observation age when comparing captured data. No bank
is emitted for an absent, malformed or expired message. Within a fresh
message, valid zero sets the corresponding mask bit. In v1, null and invalid fields
both clear it and use zero padding. The wire mask cannot distinguish those
two cases. The separate `invalid` array identifies rejected fields locally.
A supplied consumer list appears in `unmapped` because the scalar bank has
no consumer slots. Never treat a missing field as measured zero.

The host adapter test passes fresh contract fixtures through the encoder and
the real FC16 decoder using an in-memory endpoint. Production assignments
remain unset. Verify bus ownership, physical settings, address allocation,
source heartbeat and sequence handling separately before commissioning.

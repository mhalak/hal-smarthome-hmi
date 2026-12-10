# Energy data contract v1 (read-only)

Status: v1 for #7. Sign convention and consumer defaults decided 2026-12-04; source mapping still open. Transport independent: it describes values, not a wire format. No writes to equipment, no credentials.

The live wire format is one MQTT message per update: see the [live energy update contract](energy-update-contract.md) (#104).

Schema: [`shared/schemas/energy_snapshot.v1.schema.json`](../../../shared/schemas/energy_snapshot.v1.schema.json). Fixtures: [`shared/fixtures/energy/v1`](../../../shared/fixtures/energy/v1). Reference consumer: `tools/energy_contract.py`.

## Snapshot

`contract`, `sent_at`, and `measurements.{pv_power, grid_power, house_power}`; each measurement has `value` (W), `unit` (`"W"`), `sampled_at` (UTC, time of measurement, not of sending) and `quality` (`good`, `unavailable`, `bad`).

- **Units and sign:** watts only. `grid_power` is positive for import and negative for export, per [HMI-ENG-003 and the energy requirements](../requirements/energy_overview_requirements.md) (decided 2026-12-04). A producer converts each source's native sign to this convention (`native_sign` in the [source mapping](energy-source-mapping.md)). `pv_power` and `house_power` are never negative. Energy counters (Wh/kWh, VT/NT) are out of scope for v1.
- **Battery:** not part of v1. The reference configuration has no battery. A consumer config of `battery != "absent"` disables derivation; unknown battery power is never treated as zero (HMI-ENG-016).

## Consumer rules

A consumer config has `stale_after_s`, `max_skew_s` and `battery`. v1 defaults (decided 2026-12-04, `DEFAULT_CONFIG` in the reference consumer and `consumer_defaults` in the source mapping):

| Setting | Default | Meaning |
| --- | --- | --- |
| `stale_after_s` | 30 | A reading older than this is `stale`. |
| `max_skew_s` | 5 | Tolerated clock difference: a reading up to 5 s in the future is accepted, and PV and grid samples may differ by at most 5 s for house derivation. |
| `battery` | `absent` | The reference configuration has no battery. |

Revisit both numbers once source update intervals are known: `stale_after_s` should be at least three source update intervals.

**Whole-snapshot rejection.** The envelope is checked first (`snapshot_errors` in the reference consumer). The whole snapshot is rejected, so every reading is `invalid` and grid flow is `unknown`, when: the contract version is not `smarthome.energy.snapshot/1`; `sent_at` is missing or has no timezone; `measurements` is not an object; a measurement key is not one of `pv_power`, `grid_power`, `house_power`; a measurement is not an object; or the envelope has an unknown field. A producer that sends an unknown key is out of contract, so none of its readings are trusted. Problems inside one measurement only invalidate that reading.

| State | When | Shown as |
| --- | --- | --- |
| `valid` | `quality=good`, numeric finite value within ±1 MW, unit `W`, sign rule holds, age ≤ `stale_after_s` and not more than `max_skew_s` in the future. **Zero is valid.** | the value |
| `missing` | key absent, `quality=unavailable`, or no snapshot at all | unavailable |
| `stale` | sample older than `stale_after_s` | unavailable (the old value is not shown) |
| `invalid` | `quality=bad`, wrong type or unit, negative PV/house, implausible magnitude, bad or timezone-less timestamp, future timestamp; or the whole snapshot was rejected (below) | unavailable (never clamped) |

Missing, stale and invalid are never rendered as zero (HMI-ENG-007).

**Grid flow:** `import` > 0, `export` < 0, `zero` exactly 0, `unknown` unless the grid reading is valid. Any display deadband is a UI decision, not part of the contract.

**House power.** A measured, valid `house_power` is always preferred. Derived `house = pv + grid` is allowed only when all hold: `house_power` is *missing* (not stale or invalid, so a fault is not masked), `battery` is `absent`, PV and grid are both valid and their `sampled_at` differ by ≤ `max_skew_s`, and all values share the AC-side boundary. A negative result is `invalid`, not clamped. Derived values are marked `source: derived`.

**Loss of source and reconnect.** A producer that loses a source sends `quality=unavailable` with `value: null`, or stops sending. Either way the consumer reaches `missing` or `stale` within `stale_after_s` and recovers by itself on the first fresh `good` snapshot. No latching.

## Sharing fixtures

Producer tests must emit each fixture's `snapshot`; the firmware consumer must reach each `expect` from `snapshot`, `now` and `config`. The Python reference is the executable specification until the firmware consumer exists. Run:

```powershell
python -m unittest discover -s hmi/tests/unit -v
python tools/energy_contract.py
```

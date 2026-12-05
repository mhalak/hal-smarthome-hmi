# Energy source mapping (#7)

Method: inspected the repository (`hmi/docs`, `ha/`, `shared/`, tools) for source definitions: entity IDs, Modbus registers, gateway topics. **None exist.** The only measurement sources named are the TAC4300CT meter, "dedicated meters or integrated devices exposing power through SmartHome or the gateway", and Home Assistant as logger. No live HA instance or gateway was accessed. Nothing below is guessed; unknowns are the finding.

## Mapping

| Quantity | Source ID / register | Unit, scaling | Meter boundary | Cadence | Sign | Status |
| --- | --- | --- | --- | --- | --- | --- |
| PV production power | **UNKNOWN** | UNKNOWN | UNKNOWN (inverter AC output vs. DC; must match grid meter) | UNKNOWN | contract: produced = positive | not verified |
| Whole-house load power | **UNKNOWN** | UNKNOWN | UNKNOWN. May be measured or derived (below) | UNKNOWN | contract: positive | not verified |
| Signed grid exchange | **UNKNOWN**. TAC4300CT is a candidate, not confirmed to be the grid-point meter | UNKNOWN | UNKNOWN | UNKNOWN | contract: import +, export − (decided); meter native sign UNKNOWN | not verified |

The mapping lives in [`shared/config/energy_source_mapping.v1.json`](../../../shared/config/energy_source_mapping.v1.json). Each source is `unknown` with every hardware field `null`, plus a `needed` note. `python tools/energy_contract.py` and the unit tests reject a placeholder that carries any value, and a `verified` source that lacks one. To verify a source, set `status: verified` and fill all of: `path` (`gateway`, `home_assistant` or `modbus`), `device`, `source_id` (register, gateway point or HA entity ID), `native_unit`, `scale_to_w`, `native_sign` (`same_as_contract` or `inverted`), `boundary`, `cadence_s`, `verified_by`, `verified_on`. `to_contract_w()` converts a raw reading with these fields and refuses unverified sources.

## Facts to obtain before mapping

1. Which device is the grid-point meter and which TAC4300CT registers or SmartHome/gateway points expose active power; its native sign and scaling.
2. Inverter model, its AC/DC coupling and where PV power is measured.
3. Whether a whole-house load meter exists; otherwise house load is derived (see the [contract](energy-data-contract.md)), which needs a common AC-side boundary.
4. Update interval of each source and what the bus can carry (the 24-hour trend is a separate open decision).
5. Who owns the RS485 bus and whether the HMI is allowed on it.

## Supported read-only paths

| Path | Description | Pros | Risks and prerequisites |
| --- | --- | --- | --- |
| A. Gateway-side producer publishes the snapshot | A producer near the sources reads existing points and publishes `energy.snapshot/1` to the HMI | Display independent of sources; one place for scaling and sign; fits fixtures | Needs a producer, a chosen transport and an HMI network or bus link |
| B. HMI reads Home Assistant | Consume HA entities for PV, grid, house | Sources already normalised if present | Needs HA entity IDs and a read-only token on the HMI (credential storage, network); HA is not a cabinet dependency |
| C. HMI reads the meter directly | Modbus RTU on the HMI | No middle layer | HMI becomes a bus participant; collision, ownership and address risk; scaling in firmware |

**Recommendation:** start with path A. It keeps display logic independent of transport, puts scaling and sign in one testable producer, and the HMI only consumes the contract. Prerequisites: items 1–5 above and an agreed transport. Paths B and C remain candidates if A's producer cannot be hosted; both would implement the same contract. No path may require writes to equipment.

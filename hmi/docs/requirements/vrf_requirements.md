# Screen 04 — VRF / Air Conditioning

Status: user-approved separate logical screen; detailed requirements and visual design deferred until a supported VRF system is commissioned and integrated. Shared indoor-temperature overview and zone detail are agreed; VRF-specific statistics remain subject to confirmed telemetry. No vendor telemetry or control capability is assumed.

## User story

As a resident, I want a dedicated overview of the VRF air-conditioning system after it is commissioned, so I can inspect the available operating states and indoor-unit measurements without overcrowding the heating, DHW and ventilation screen. I want to see the same indoor temperature and floor-plan zone detail from either overview, while keeping VRF-specific statistics on Screen 04.

| ID | Requirement | Verification |
| --- | --- | --- |
| HMI-VRF-001 | VRF / Air Conditioning shall be a separate logical information view, following the shared GUI navigation, adaptive layout and contextual settings requirements, rather than a panel on Screen 03. | Demonstrate independent navigation when enabled and verify Screen 03 contains no VRF section. |
| HMI-VRF-002 | The VRF view shall support a configurable collection of indoor units/zones and available operating measurements from the verified SmartHome integration, without assuming a fixed unit count or unsupported capabilities. | After commissioning, test representative and missing source data and addition/removal of units. |
| HMI-VRF-003 | The view shall distinguish unavailable, stale and unsupported data from valid idle/off states. | Exercise disconnected integration, missing unit telemetry and valid off states. |
| HMI-VRF-004 | Screen 04 shall display the same shared recognizable house graphic, representative indoor average temperature and zone coverage as Screen 03, and open the same floor-plan temperature detail view on selection. Both entry points shall use the same zone inventory, source-selection/aggregation policy, freshness rules and configuration. | Open both screens with identical input data; verify consistent indoor average, coverage and zone readings. |
| HMI-VRF-005 | The shared zone-temperature detail shall return to the originating overview (Screen 03 or Screen 04) and shall not require a separate copy of floor plans or zone configuration for VRF. | Enter from both screens, select floors and navigate back; verify return context and common configuration. |
| HMI-VRF-006 | The VRF overview shall reserve configurable space for relevant VRF-specific operating statistics and diagnostics, selected from confirmed post-commissioning telemetry. It shall adapt to available metrics and shall not fabricate unsupported readings. | After commissioning, configure available metrics; verify rendering and unavailable/unsupported handling. |

| HMI-VRF-007 | The VRF overview layout shall accommodate the a synthetic reference configuration of nine indoor units, with each unit individually identifiable and its available operating status accessible. The collection shall remain extensible; the initial count of nine shall not be hard-coded as the maximum. | Demonstrate nine distinct units at 800 × 480, including mixed active, idle, fault and unavailable states; test additional units and long names without clipping. |
| HMI-VRF-008 | When reliable matched thermal-output and electrical-input measurements or a validated manufacturer-reported efficiency metric are available, the VRF diagnostics shall display heating COP and an appropriate separately labelled cooling efficiency metric (e.g. EER in W/W). Unsupported or invalid ratios shall be unavailable, not zero. | Verify heating and cooling mode separation, matching measurement boundaries and intervals, zero input, missing data and reported-metric semantics. |

## Reference configuration and layout

Use nine synthetic units as a layout reference. Confirm model numbers, room assignments and telemetry for each installation. A compact 3 × 3 unit-status grid is a candidate for the reference viewport, rather than the earlier three-row illustrative diagram. Show stable short names/IDs and states, with full details on selection; preserve a prominent system-wide fault summary even when individual units overflow. Exact placement, grouping by floor, and number of simultaneously visible items are open design decisions. Do not assume one indoor unit per temperature zone.

## Efficiency diagnostics

COP is the ratio of useful heating output to electrical input over a compatible operating boundary and time interval. Cooling efficiency is separately labelled with its actual definition and units. Prefer verified device telemetry or supported backend-derived values rather than inferring thermal output from electrical consumption alone. Candidate statistics include current valid efficiency and an energy-weighted period efficiency (sum of useful thermal energy divided by corresponding electrical energy), with clear operating mode, period and measurement coverage. Define treatment of standby, auxiliary equipment, defrost and mixed modes before presenting period metrics. Do not assume reliable per-indoor-unit efficiency can be calculated for a shared outdoor unit.

## Candidate features — not approved in detail

Overall system status, outdoor unit load or compressor frequency/modulation (native units or validated percentage only), active/available indoor unit count, per-unit operating mode, room temperature, setpoint, fan state, heating/cooling demand, available diagnostics and faults. Candidate historical statistics: operating duration by mode, starts/cycling, demand or modulation trend and energy consumption if reliable data are available; time range, aggregation, and actual chart selection are TBD. Reuse shared chart and status components where appropriate. Shared house average measures the configured house zone temperatures; equipment-local intake/return temperatures are separate readings and must not silently replace the canonical zone temperatures. Electrical consumption belongs in Energy Overview unless a separate cross-reference is agreed. Initial scope is monitoring; control, scheduling and maintenance actions require a separate decision. Decide whether the view is enabled/participates in AUTO rotation before integration and how navigation/page count reflects enabled screens. Candidate: keep disabled until usable telemetry exists.

## Follow-up after commissioning

Confirm exact indoor/outdoor unit model, available sensors/commands, source mapping, units and data freshness, zone relationships and actual user needs. Reuse the shared design language and mandatory common house/floor-plan component from [Screen 03](heating_dhw_hvac_requirements.md). Finalize the VRF-specific visual proposal only after commissioning; the shared component must not depend on VRF telemetry being available.

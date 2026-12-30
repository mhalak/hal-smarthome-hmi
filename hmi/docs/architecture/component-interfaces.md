# Component interface specification — V4

Initial contract baseline for #63. IMPLEMENTED means a named operation is present in source, not that every consumer or physical path is commissioned. PARTIAL means related implementation does not fulfill the proposed contract. PLANNED means approved work remains open; PROPOSED means a candidate operation needs detailed review. Verification is credited only after tests run on the exact candidate.

Each contract identifies provider, required consumers, operations, data ownership, execution context, failures and verification. Use bounded buffers, explicit result and validity, documented memory lifetime, threading and blocking. Invalid/missing/stale is not zero. Monotonic time is distinct from UTC. Preserve commissioning gates; no placeholder may pretend to succeed. Use only permitted V4 dependencies; the composition root orchestrates startup. Header separation is not runtime authorization.

## Inventory

Paths are relative to hmi/firmware/components. Target operations below are conceptual names, not claims that corresponding functions exist.

| ID / provider | Existing API or implementation | Remaining operations or gaps | State |
| --- | --- | --- | --- |
| I-DASHBOARD / application dashboards | Energy, Water, Heating, VRF, Cabinet overview create/render; some close_details; private touch diagnostic | Common init/create/activate/deactivate/update/status; GMR-driven values; Cabinet array lifetime | PARTIAL |
| I-GUI / GUI framework | product_ui.h: product_ui_create, product_ui_note_input | register/show/active dashboard, settings, lifecycle | PARTIAL |
| I-GMR-EXPLORER / application | gmr_explorer_model.h: init/query/refresh/next/previous; gmr_explorer_view.h: create/update/close_details; read-only | integration into the common dashboard lifecycle; any write path stays out of scope | PARTIAL |
| I-NAVIGATION | hmi_navigation.h: init, note_input, move, observe_activity, tick | explicit set_mode/configure/get_state if needed | PARTIAL |
| I-CLIMATE | hvac_view_model.h, indoor_zone_view.h | shared GMR zone inventory, zone/floor/house averages and coverage | PARTIAL |
| I-GMR-DATA | gmr_data.h | migrate legacy Energy path (#51) and other consumers | IMPLEMENTED operations; integration PARTIAL |
| I-GMR-REGISTRY | gmr_registry.h | migrate consumers to least necessary port | IMPLEMENTED operations |
| I-GMR-MANAGEMENT | gmr_management.h: lifecycle, registration, expiry, atomic dynamic membership | central registration/expiry ownership, durable manifest activation and producer fencing | IMPLEMENTED operations; integration PARTIAL |
| I-DIRECTORY | gmr_ledger.h: create/destroy/revision/apply/find/used/at/encoded_size/encode/decode | reverse address/topic lookup, persistent ledger+manifest activation (#53/#54) | PARTIAL |
| I-COLLECTION | gmr_collections.h: gmr_collection_plan; ledger placement and GMR atomic membership primitives | typed metadata, descriptor construction, transactional manifest persistence and instance query API | PARTIAL #53 |
| I-COMM | comm_service.h for startup, snapshots and diagnostics, comm_actions.h for [optional outbound requests](gateway-relay.md), communication_adapter_c.h for transport inputs and lifecycle | lifecycle/status/statistics, service stop, retire legacy snapshot | PARTIAL |
| I-RTU | communication_rtu_framer.h: init/push/mark_bad/boundary/stats; adapter on_rtu_frame | mapped FC03/04/06/16 and the read-only registry directory window (#87) are implemented in the adapter; remaining: board-level RS-485 port separation, commissioning of wire constraints #54 | PARTIAL |
| I-MQTT | communication_mqtt_session.h: topic plan, begin/end, subscription ACK, fragments, reconnect delay; adapter message/connection input; communication_energy_update.h: live energy update message parser (#104) | named read/state/set/ack (#70) and the directory page/field protocol (#89) are implemented; remaining: authenticated session and publish semantics #54 | PARTIAL |
| I-SYSTEM | system_manager.h: system_manager_start | init/stop/state/component_status/version/uptime | PARTIAL |
| I-CONFIG | hmi_settings_store.h: hmi_settings_load/save | typed staged updates, validate/commit/discard/revision, shared storage | PARTIAL |
| I-LOGGER | logger.h for bounded early records and hmi_timeline.h for volatile display events drained by System Manager | Target console routing validation and physical correlation | IMPLEMENTED |
| I-DIAG | bounded central errors and atomic copied status; System Manager publisher | Read-only System health GUI consumes snapshots; physical validation pending | PARTIAL |
| I-HISTORY | placeholder | register/append/query/statistics/status, retention | PROPOSED |
| I-LVGL | external LVGL widget/event/render API | use vendor API, no duplicate wrapper | IMPLEMENTED external API |
| I-GRAPHICS | graphics_start; display/touch/adapter startup and GUI creation lock | runtime stop/restart deferred; LVGL owns render/input | PARTIAL |
| I-DISPLAY | Waveshare combined init/backlight | display lifecycle/flush/resolution abstraction | PARTIAL |
| I-TOUCH | combined Waveshare init and GT911 | coordinates/pressed state lifecycle; avoid duplicate LVGL input path | PARTIAL |
| I-RS485 | communication_uart.h: comm_uart_open, pin policy/injected driver operations | separate BSP open/close/read/write/line events | PARTIAL |
| I-NETWORK | ESP MQTT driver Wi-Fi/network glue | init/connect/disconnect/link status | PARTIAL |
| I-STORAGE | direct NVS in settings and communication; hmi_storage_port.h providers for settings, communication and the energy history partition | open/read/write/commit/close with typed errors | PARTIAL |
| I-TIME | hmi_time_port.h: monotonic and UTC reads; SNTP clock-sync owner with UTC trust (hmi_time_sync_start, hmi_time_utc_trusted) | compatible clock domains for other consumers | PARTIAL |

## Machine-readable catalog and traceability (#75)

[`hmi/firmware/architecture/interfaces.json`](../../firmware/architecture/interfaces.json) is the machine-readable form of the inventory: for every interface it names the status, owner, tracking issue, public headers, operations (IMPLEMENTED or PLANNED) and the tests that exercise it. `python tools/check_interface_catalog.py` runs in the `hmi-reference` CI job and fails when

- the catalog and this inventory table disagree on the set of interface IDs or on the leading state;
- a listed header or test file does not exist;
- an IMPLEMENTED operation is not declared in the interface's headers;
- a PLANNED operation already appears anywhere in the firmware sources (the catalog is stale, or a placeholder is pretending to exist);
- a PROPOSED interface has headers or implemented operations, or an IMPLEMENTED interface has PLANNED operations or no test;
- a public header (`INCLUDE_DIRS`) of any component is neither claimed by an interface nor listed in `unclaimed_public_headers` with a reason.

Planned operation names in the catalog are conceptual placeholders, not agreed APIs. Where no owner or tracking issue has been decided, the catalog says `unresolved` explicitly; that is an open item, not a completed assignment. A passing check proves traceability between catalog, headers and tests only; it is not an authorization test and not a hardware verification.

## GMR contract — increment 1

Provider: portable core gmr/src/gmr.cpp. The previous gmr.h remains a compatibility umbrella. Types, ABI, names, storage and runtime semantics are unchanged. Three independently includable C/C++ headers define the provided interfaces.

| Port | Existing operations | Required consumers / semantics |
| --- | --- | --- |
| I-GMR-DATA | gmr_global | Shared non-owning registry, lazy initialization; NULL on allocation failure, never destroy |
| I-GMR-DATA | gmr_read, gmr_read_batch | Application/transport/system/simulator subject to actor policy; caller supplies now_ms; batch coherent; result and quality separate |
| I-GMR-DATA | gmr_write, gmr_write_batch | Authorized producers; batch all-or-nothing; reject invalid type/range/access/out-of-order input |
| I-GMR-DATA | gmr_read_batch_fenced, gmr_write_batch_fenced | Same as the batch operations, but executed only if the structural revision still equals the caller's expected revision, checked under the same lock as the operation (no check-then-act gap); otherwise nothing is read or written and GMR_CONFLICT is returned, as for membership replacement |
| I-GMR-DATA | gmr_read_logical, gmr_write_logical | Transport/debug subject to policy; odd logical indices name-only, even values; physical Modbus words separate |
| I-GMR-DATA | gmr_changes_since | Authorized observers; coalesced generation watermark and caller capacity; BUFFER_TOO_SMALL does not advance through |
| I-GMR-DATA | gmr_cabinet_start, gmr_cabinet_bound, gmr_cabinet_publish, gmr_cabinet_display, gmr_cabinet_view, gmr_cabinet_feedback, gmr_cabinet_sample, gmr_cabinet_disconnect | [Cabinet snapshot](modbus-register-map.md#cabinet-details) with per-position freshness and view correlation. Whole-block telemetry only. |
| I-GMR-REGISTRY | gmr_find, gmr_describe, gmr_search | Authorized lookup/metadata consumers; canonical names and copied descriptors; bounded search, continue after last handle |
| I-GMR-REGISTRY | gmr_find_by_modbus | Transport physical lookup by 0-based word address; returns handle, word offset, structural revision and (optionally) the descriptor, copied under the same lock only after that operation's access check (a write-only entity gives its descriptor to its writer; gmr_describe stays read-gated); READ/WRITE checked separately; unmapped never found; outputs untouched on error; caller enforces whole-value access and keeps one revision for the fenced batch |
| I-GMR-REGISTRY | gmr_versions | Observe structural revision and value generation independently |
| I-GMR-MANAGEMENT | gmr_create, gmr_destroy, gmr_storage_bytes | System/management/tests; bounded creation; destroy only after users stop; never destroy shared global |
| I-GMR-MANAGEMENT | gmr_register | Trusted registration owner; compatible repeat idempotent, incompatible conflicts; explicit slots stable, auto slots boot-local until #53 |
| I-GMR-MANAGEMENT | gmr_expire | Designated periodic owner; makes quality transitions observable, read evaluates age without modifying state |

### Data types, lifetime and concurrency

gmr_types.h defines descriptors, values, samples, handles, status, actor masks and bounds. Registry owns copies; caller owns supplied buffers and output copies. No allocation during read/write/register. Existing core synchronizes operations internally; no callbacks or locks cross API boundary. Do not call from ISR; task callers may contend for the internal mutex. Creation/destruction requires lifecycle coordination. Actor masks constrain trusted firmware calls, not external authentication. Transport must authenticate/authorize external callers. Header split does not enforce runtime access or migrate all existing umbrella consumers.

### Verification mapping

- test_gmr.py: access policy, idempotency/conflicts, typed data, valid zero, invalid inputs, stale/expiry, atomic batches, change watermark, concurrency, C ABI compatibility. Existing C++ test now includes the three explicit role headers; C bridge retains umbrella.
- test_gmr_interfaces.py: independent C99/C++17 header compilation, compatibility umbrella and management declaration visibility. Negative compilation is not an authorization test.
- test_gmr_ledger.py: stable placements, tombstones, atomic revisions, encoding and corrupt input. Directory/collection integration belongs to #53.
- Reference/host tests and production/bench firmware builds on exact PR are merge gates. Physical testing separate.

### Atomic dynamic membership

See [atomic membership contract](gmr-atomic-membership.md) for the new management operation `gmr_replace_dynamic`, structural revision CAS, reserved ranges, tombstones, concurrency and `test_gmr_membership.py`. See [collection planner](gmr-collection-plan.md) for schema/manifest identity validation. These are implemented primitives, not an activated persistent inventory or remote provisioning path.

## Next increments

1. Complete directory/collection contract with #53 and communication with #54; avoid parallel allocator or transport changes.
2. Dashboard/GUI/navigation contracts and GMR migration #51.
3. System/configuration/diagnostics/history; decide persistence/reporting boundaries before adding APIs.
4. Graphics and BSP ports; extract existing implementations, preserve hardware behavior.
5. Dependency checks are enforced by `tools/check_architecture.py` (#75); interface traceability is enforced by `tools/check_interface_catalog.py` (#75). Remaining: verify catalog operations against compiled symbols once the placeholder ports are agreed.

This is an inventory and first detailed contract, not a completed specification of every future operation or a hardware test report. Review signatures, errors, memory and concurrency contracts before each subsequent implementation.

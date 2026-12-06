# V4 hardware integration readiness scope

Reconciliation of public milestone #21 and architecture umbrella issues #19/#20
against main `b92929aff5a26ec08643f3d8fbfa5f167fa33deb` (merged #39).
The V4 diagram is the target logical architecture; the interface inventory
may remain PARTIAL where a later capability is not required for this milestone.
Conceptual PLANNED names in the catalog are not necessarily missing functions
or approved signatures. Do not implement a placeholder just to change its status.

| Boundary | First hardware milestone implementation | Remaining scope / deferral |
| --- | --- | --- |
| Application, GUI, navigation | Common bounded dashboard lifecycle and LVGL ownership; GMR-only Energy, read-only Explorer, shared Heating/VRF dynamic GMR inventory (#15, #18, #23). | Full live Water, Heating, VRF and Cabinet, writable Explorer, generalized dashboard injection and visual polish are deferred. |
| GMR, directory, collections, configuration | Role-specific GMR ports; stable mappings, schema/instance validation, durable activation and rollback, copied revision-fenced collection query and boot recovery (#16). | #22: authorized remote manifest delivery and owner/session handoff on both alternative transports. No independent allocator or query API redesign. |
| Communication | Mapped RTU and named MQTT telemetry, directory reads, exclusive selection, portable session/reconnect and expiry contracts (#17, #8). | #22: remaining manifest delivery and parity; real transport configuration and physical commissioning are #11. No automatic failover or equipment control. |
| System, settings, diagnostics | System Manager composition, typed settings model, bounded diagnostics and System health read-only GUI (#24). | Runtime stop/restart, generalized settings transactions and history deferred; no dummy success or unbounded persistence. |
| Graphics and BSP | Graphics startup/lock boundary, board pin policy, storage/time provider ports and ESP adapters; GMR durable storage and monotonic system time are actual consumers (#25). | Full display/touch/RS485/network port separation, graphics restart, legacy NVS migration and UTC synchronization ownership are deferred unless required to resolve a milestone defect. |
| Architecture assurance | Source/component layout, dependency policy with empty exception baseline, machine-readable catalog and enforced traceability (#26). | Catalog names/statuses describe the contracts rather than a completeness gate for every V4 feature. Refresh historical issue references and operation mappings alongside their owning increments; compiled-symbol tracing is future work. |

## Gates not waived

- #22 must deliver and verify the authorized manifest path for each transport,
  disabled by default, including handoff, session fencing, parity and rollback.
- #27 must verify the synthetic producer-to-GMR-to-Energy/Explorer path, loss,
  reconnect, isolation, membership changes and restart/rollback; the exact
  final main needs all applicable green CI, both firmware variants, dependency
  lock and artifact digests, and the bench recovery/test protocol.
- #11 remains physical acceptance: cold boot/display/touch, recovery, soak,
  isolated MQTT/RTU testing and verified read-only real data. No release,
  flash, production commissioning or equipment commands are authorized here.

A passing architecture/catalog check demonstrates static boundary and traceability
rules; it does not demonstrate runtime authorization or physical behavior.

Physical handoff uses the [hardware integration acceptance protocol](../runbooks/hardware_integration_acceptance.md); it is not itself physical evidence.

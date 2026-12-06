# SmartHome HMI — Layered Software Architecture (V4)

**Status:** Owner-approved target logical architecture (2026-12-05). This is not a verified AS-IS dependency graph or a claim of AUTOSAR compliance.

![SmartHome HMI layered architecture V4](layered-software-architecture-v4.svg)

The AUTOSAR-inspired layout uses vertical alignment to show intended architectural interfaces. A horizontal boundary between vertically adjacent blocks represents a permitted interface; side-by-side proximity does not imply a dependency. This is a structural view, not a call graph or a direction-of-data-flow diagram. The shared foundation does not grant every component direct access to every peripheral.

## Responsibilities and boundaries

| Area | Responsibility |
| --- | --- |
| Application Software | Energy, Water, Heating, VRF, Cabinet and Diagnostics dashboards; domain logic and GUI framework. |
| Application Service Interfaces | Logical public API boundary for GMR and platform services; not a new generated RTE or mandatory forwarding component. |
| Platform Services | Configuration, System Manager, early Logger, Diagnostics and proposed History Service. Reach platform storage/time independently of communication. |
| Data Services | GMR: authoritative current-value registry, metadata, quality, access policy, directory and collections. |
| Communication Stack | CommunicationAdapter and Modbus RTU / MQTT transport implementations. Translate external traffic into the GMR API, without a second authoritative value store. |
| Graphics Stack | LVGL and ESP LV Adapter; independent rendering and touch event path. |
| Hardware Abstraction / BSP | Logical platform interfaces for storage/time, RS485, networking, display and touch. Actual board-specific ports and ESP-IDF integrations are implementation details. |
| ESP-IDF / FreeRTOS | MCU/platform drivers and runtime foundation. |

## Dependency rules

- Applications use GMR and platform service APIs for data and services; no protocol addresses or topics in dashboard/domain code.
- Communication calls the GMR API; GMR does not call communication or LVGL. Its portable core has no board dependency.
- Modbus RTU and MQTT are alternative configured paths; only one is active at a time. No automatic failover.
- GUI rendering and touch events use LVGL and its platform adapter; they do not pass through GMR or CommunicationAdapter.
- Platform services use appropriate storage/time/runtime interfaces; they do not route local configuration persistence through the communication stack.
- History is distinct from authoritative current values; any future history implementation requires an explicit interface and bounded storage policy.
- MANUAL navigation does not authorize equipment commands. Existing commissioning, access policy and deployment gates remain unchanged.

- The application entry initializes Logger, then Diagnostics, then System Manager. Logger is independent of other HMI services and normal BSP startup. See [Early diagnostics architecture](early-diagnostics.md).

## Representative paths

- Telemetry: RS485 or network → Modbus RTU or MQTT → CommunicationAdapter → GMR → application logic → dashboard.
- Touch: touchscreen → touch driver / BSP → ESP LV Adapter / LVGL → GUI.
- Display: GUI → LVGL → ESP LV Adapter → LCD driver / BSP.
- Local settings: application → configuration service → storage interface → NVS.

## Implementation status

The asterisk (*) marks proposed standalone services: System Manager, Diagnostics Manager and History Service. Configuration and BSP groupings are logical boundaries, not claims that all corresponding adapters have already been extracted. The GMR core and transport drivers exist; complete GMR adoption, persistent address directory and dynamic collections are incremental work. Exact implementation dependencies, task ownership, memory limits and hardware validation remain separate verification activities.


## Component contracts

See [Component Interface Specification](component-interfaces.md) for the interface inventory, implementation gaps and GMR role contracts (#63).

For the public first hardware milestone, see [V4 readiness scope](hardware-readiness-scope.md): implemented boundaries, remaining merge gates and explicit deferrals.

# HMI firmware component layout — V4 migration

See the [approved architecture](../../docs/architecture/layered-software-architecture.md). This is the first structural increment (#61); no runtime feature change intended.

| V4 area | Source location / build boundary |
| --- | --- |
| Application | `application/` (one ESP-IDF component with dashboard, domain, navigation and GUI subdirectories) |
| Data services | `gmr/` (existing component; directory and collection placeholders are not built) |
| Communication | `communication/` (existing component; adapter, RTU, MQTT and ESP ports retain their paths) |
| Platform services | `platform_services/configuration/`, `platform_services/system_manager/`, `platform_services/logger/` and `platform_services/diagnostics/` (explicit ESP-IDF components); history placeholder |
| Graphics | LVGL / ESP LV Adapter (managed dependencies); `graphics/` reserves the future port |
| BSP | `bsp/` (existing combined Waveshare display/touch driver; reserved RS485, network, storage and time ports) |
| Entry point | `../main/main.c` (initializes Logger and Diagnostics, then delegates to System Manager); existing Kconfig and dependency manifest remain in main |

## Transitional exceptions

- System Manager is the composition root and retains the existing startup sequence, including graphics initialization and GPIO reservations. Extract graphics lifecycle and board pin ownership separately.
- The Waveshare BSP header still exposes ESP-IDF and ESP LV Adapter types. Configuration and communication still access NVS independently. UART/network and clock implementations are unchanged.
- The application retains the existing Energy snapshot bridge pending #51; GMR and communication integration work keeps existing paths and API contracts. Domain/view models are grouped by dashboard; stricter private/public boundaries and automated architecture checks are follow-up work.
- Diagnostics touch test remains in GUI framework pending a dedicated view. Placeholder source files are comment-only and not in any build source list; they do not represent working features.

## Architecture checks (#75)

`python tools/check_architecture.py` compares the actual component `CMakeLists.txt` requirements and the project `#include` edges with the approved V4 rules in `hmi/firmware/architecture/rules.json`: forbidden requirements and includes (for example GMR to communication, GUI or BSP; application to communication or BSP; communication to GUI), undeclared dependencies on another project component, and use of another component's private headers. The System Manager is the explicit composition root and is exempt from the forbidden rules only. Transitional edges that exist today are listed with a reason in `hmi/firmware/architecture/baseline.json` (currently none): a new forbidden edge fails, and a baseline entry whose edge disappeared fails too, so the list only shrinks. `python tools/check_architecture.py --report` also lists baselined edges. The checker runs in the host unit suite (`hmi/tests/unit/test_architecture_dependencies.py`, synthetic positive/negative trees plus the real tree) and as its own CI step. It checks edges, not behavior, and says nothing about interface contracts or hardware.

## Build and tests

Production and bench use the same component layout; only the existing simulator switch selects synthetic Energy scenarios. Existing managed dependency manifest/lock and NVS schema are unchanged. Host test include paths follow the relocated modules; run `python -m unittest discover -s hmi/tests/unit -v` and both existing firmware CI variants before merging.

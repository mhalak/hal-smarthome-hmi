# First hardware integration acceptance — #11 / #21 / #27

This is the test protocol, not a test result or an authorization to flash.
The software gate (#21) must pass before physical acceptance (#11). Use only
synthetic fixtures and isolated lab infrastructure; no live equipment commands,
site credentials, addresses or production configuration in Git.

## Entry and recovery gates

- [ ] Record the exact final public main SHA after #22 and #27 merge, reference
  and coverage runs (each measured scope >=90%), and all successful firmware
  variants. Production is built only on a manual run, so dispatch the firmware
  workflow on that exact SHA (also for a test/doc-only final SHA); do not reuse a prior SHA's artifacts as evidence.
- [ ] Record ESP-IDF image/version, dependency-lock SHA256, artifact IDs,
  variant, app/bootloader/partition SHA256 and sizes from the corresponding
  CI jobs. Download and independently compare file digests; verify artifact
  retention and preserve a recoverable copy before use.
- [ ] Confirm board revision (target Waveshare ESP32-S3-Touch-LCD-7 Rev 1.2),
  physical serial port, working baseline (#6), known-good image and compatible
  flash layout. Preserve device data privately if needed. Record recovery
  method and permission; no blanket NVS erase.
- [ ] Obtain explicit USB bench-flash authorization first. Disconnect all
  live bus/network/equipment paths. Use only the matching artifact flash
  arguments and authorized firmware variant. All variants use the 4 MiB
  factory app layout in `hmi/firmware/partitions.csv` (no OTA). Images built
  before that change used a 1 MiB or 1.5 MiB app: always flash the partition
  table with its image, and restore the known-good layout and image together
  during recovery. Record serial boot logs. Flash
  success alone is not evidence of working UI.

## Test matrix

Mark each case PASS, FAIL, BLOCKED or N/A with a reason. Failures include
actual/expected, reproduction, screenshot or serial excerpt and exact SHA.
Existing page-specific runbooks supply detailed interactions; when they
describe an older demo, the final candidate's actual configuration and
GMR paths govern these checks.

| ID | Setup / action | Expected |
| --- | --- | --- |
| HW-01 | Cold boot three times and reset once on the bench image | Stable landscape 800x480 display, no crash/restart loop; correct boot and System health status. |
| HW-02 | Touch all corners and center; arrows in both directions, repeated page changes | Correct touch alignment and single event per tap; all enabled pages reachable; no freezes, unexpected navigation or overlapping controls. |
| HW-03 | AUTO rotation, manual navigation, inactivity; settings Apply, Cancel, timeout and reboot | MANUAL timeout returns to AUTO; Cancel/timeout discard draft; applied timing survives reboot. |
| HW-04 | Energy simulator cases in bench firmware | Import/export arrows and sign correct, valid zero shown as zero; stale/invalid/missing not displayed as zero, synthetic consumers/history marked as demo. |
| HW-05 | Cabinet bench case; Water, Heating, VRF when explicitly enabled | Existing read-only screens, detail/back paths, scroll/keyboard/search, leaks and unknown states work; no equipment control. |
| HW-06 | When Heating and VRF are explicitly enabled, open shared indoor zones and compare with Explorer | Deferred in the default three-page polish build. Both views use the same synthetic inventory and current values; labels and quality agree with GMR; close/reopen without stale UI. |
| HW-07 | Diagnostics System health and GMR Explorer | Status and bounded error table render safely; search, pagination and displayed sample quality/value agree with producer; no writable controls. |
| HW-08 | 30 minute synthetic soak, periodic page traversal, settings and zone details if enabled; sample free/minimum heap if available | No watchdog/reboot, lockup or persistent upward memory use; record free/minimum heap and available timing data before/after, no invented readings. |
| HW-09 | Separately authorized production-default image, no commissioned transport | No simulation controls or synthetic telemetry; Energy missing, dynamic production configuration disabled; no unexpected traffic. |
| HW-10 | Isolated MQTT lab with explicitly commissioned synthetic test configuration | Named telemetry and directory behavior per merged #22; loss/reconnect invalidates old values and only fresh input restores them; manifest authorization/rollback as below. |
| HW-11 | Isolated RTU lab with explicitly commissioned synthetic test configuration | Same semantics via mapped register and directory operations; heartbeat expiry and stale/recovery; no simultaneous MQTT ingress. |
| HW-12 | Authorized manifest fixture per transport, add/rename/remove then reboot; rejected invalid and stale-session manifest | Atomic changes only after durable owner outcome; stable survivor IDs/addresses, no resurrection after rename/remove, rollback preserves prior confirmed inventory. |
| HW-13 | Recovery rehearsal with approved known-good image and compatible layout | Recovery boots and accepts touch; prior data preserved or restored under the separately authorized procedure. |

HW-10/11/12 do **not** run by enabling live communication in the bench
simulator build. That build intentionally disables external communication;
the production defaults are uncommissioned. Use a separately approved
isolated configuration and the actual merged #22 contract. If that configuration
is unavailable, mark these cases BLOCKED, not PASS or N/A. Do not test private
addresses or credentials. Reconcile real read-only data only under separate
commissioning authorization.

## Evidence / exit

Record a row per case: case ID, SHA, variant, board revision, run/artifact ID,
date, PASS/FAIL/BLOCKED/N/A, expected/actual, and private evidence locator.
Keep board serials, logs with credentials and site details out of the public
repo; publish sanitized results and reproducible synthetic defect reports.
Link the known-good recovery artifact, exact final-main CI and digests in #11.

The software gate records host-only results and build evidence separately;
it cannot credit any physical case. Physical acceptance requires critical
boot/touch/navigation/recovery cases resolved and explicit disposition of
blocked transport or commissioning checks. No release tag or deployment
authorization follows automatically from CI or from this protocol.

Related runbooks: [Energy](energy_overview_bench.md),
[Water](water_overview_bench.md), [Heating](heating_overview_bench.md),
[VRF](vrf_overview_bench.md), [Cabinet](electrical_cabinet_bench.md),
[Navigation/settings](navigation_settings_bench.md) and
[firmware CI](../architecture/firmware-ci.md).

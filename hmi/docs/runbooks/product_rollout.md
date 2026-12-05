# SmartHome HMI rollout

Target: Waveshare ESP32-S3-Touch-LCD-7 Rev. 1.2, 800 × 480. Keep the working panel and flash layout fixed during the first iterations. This is a staged rollout; completion of one step does not certify the others.

| Step | Deployable increment | Evidence required to proceed |
| --- | --- | --- |
| 0 — Baseline | Preserve the exact demo source, dependency lock, runbook and validator in Git. Identify the known working firmware artifact and keep the factory backup locally. | Confirm boot from USB power cycle, both navigation arrows and one increment per touch. Record the SHA used for the build and match it to the artifact. |
| 1 — Product shell | Boot into Energy without sample values or charts. Display missing readings and the disconnected source state. Keep a second Diagnostics page with the touch counter. | Firmware build and reference validation; camera confirms the Energy page on a cold boot; test both arrows and several taps. No numeric power should appear without a source. |
| 2 — Live power | Wire one read-only source after documenting where PV, house and grid come from, their units, sign, timestamps and freshness. Test one path end to end before expanding. | Compare values with source on the same measurement boundary. Exercise import, export, true zero, missing data, stale data and reconnect. Do not derive house load unless measurement boundaries and timestamps agree. |
| 3 — Energy V3 | Add the three-node flow, then dynamic consumers and server-backed 24 h history in separate increments. | Check signed grid exchange, history gaps and zero baseline. Verify reflow at 800 × 480, and hide battery when not configured. |
| 4 — Shared navigation and pages | Add AUTO/MANUAL and validate backlight control; then add Water, HVAC and Cabinet views separately, starting with read-only telemetry. | Verify 30 s rotation, manual inactivity reset and return after 600 s; test backlight on the actual revision. Check non-overlap, offline behavior and contextual settings before enabling each feature. |
| 5 — Equipment controls | Enable only separately approved commands after the command authority, interlocks and acknowledgment semantics are agreed. | Test rejection, timeout and reboot behavior and confirm physical state separately from command receipt. |

For each hardware candidate: build from a named revision, record the binary digest, verify the USB port, flash using the hardware runbook, cold boot, and capture the outcome on the physical panel. Stop progression if the previous step regresses. Restore the last working application if needed. Bench testing stays on USB before cabinet installation.

The first shell has no connected telemetry. The next increment must choose the verified interface between the existing SmartHome data and the panel; this plan does not choose a register map, MQTT topic or HA entity ID without source evidence.

# Water update v1

The live Water build subscribes independently to `hmi/water` at QoS 0 using the existing broker. One complete JSON object every five seconds, retain false. No heartbeat topic, writes, discovery or commands. The Water subscription is optional for Energy session readiness. Water does not refresh the Energy heartbeat.

Example with synthetic readings

~~~json
{"v":1,"flow_lpm":0.0,"total_m3":12.345,"today_m3":null,"month_m3":null,"year_m3":null,"mechroom_leak":false}
~~~

All seven keys are required once. The version is integer 1. Five non-negative finite JSON numbers or null represent flow (L/min), cumulative volume and consumption for the local calendar day, month and year (m³). HA owns the boundaries. The first periods may be partial. A null value clears only that reading. The separate mechanical-room water detector is true (wet), false (dry) or null (unknown). There is no fallback to another key. Optional main_valve_relay strings "on" and "off" indicate only relay state. All other values and missing or stale input show UNKNOWN. Additional scalar metadata is ignored. Relay commands never represent valve feedback. The regulator setting is independent of telemetry.

Optional `main_valve_position` accepts physical feedback only (`"open"` or `"closed"`). Missing, unknown or expired feedback falls back to the relay label. A closed valve greys the downstream pipe and equipment. Positive measured flow with closed feedback shows a red conflict and preserves the flow reading. Zero flow alone leaves the supply coloured.

The fragment assembler uses the existing 2048-byte JSON buffer. A malformed complete snapshot clears the readings. Retained messages cannot refresh them. After 30 seconds without a valid replacement the UI hides the readings, stops flow indication and shows unknown leak status. Link loss invalidates the snapshot immediately. Each accepted snapshot replaces the previous one atomically via the GMR Water data port. Only the active view renders changes. The port does not expose a writable register or a valve command.

For verification, check HMI_WATER subscription and accepted count in the local UART log. Valid bits 1, 2, 4, 8 and 16 correspond to flow, total, day, month and year. Leak codes 0, 1 and 2 mean unknown, dry and wet. Compare the panel to the same HA readings. Exercise stale, wet and invalid samples in host tests only.

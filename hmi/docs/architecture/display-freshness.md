# Energy and Water display freshness

Each dashboard tracks the time of its own last accepted sample. The MQTT
indicator follows the connection independently of the age of those samples.

- Under 15 s, keep recent values visible without an age warning.
- From 15 s through 60 s, show amber LAST with the age in seconds and stop flow motion.
- Above 60 s, show red OFFLINE and remove the current readings.
- A fresh valid sample clears the warning. Missing values are never filled with zero.

These are display rules. The registry and chart history do not ingest cached
values. Water leak and relay state must not be inferred from retained display
values. Valve control requires live connectivity and fresh Water telemetry under 15 s
both when pressed and when dispatched. Existing interlocks still apply.

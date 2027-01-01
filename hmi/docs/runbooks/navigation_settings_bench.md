# Navigation settings bench acceptance

All dashboards share the navigation timers. Only Energy also offers installed sources, grid connection limit and phase fuse. The live profile adds Communication and Sensors.

- Open the gear from Energy and Diagnostics. Confirm the originating view name and MANUAL mode.
- At 800 × 480 check that every option has a smaller explanation below its name and that the action bar stays in view. Check the [four source combinations](energy_overview_bench.md) and verify that changing navigation alone preserves the stored equipment selection.
- Change AUTO interval (1–3600 s) and MANUAL timeout (1–86400 s); +/-1 and larger step controls clamp at bounds.
- Cancel: return to the originating information view, with both effective timing values unchanged.
- Apply: validate and persist one versioned NVS record before adopting both timing values; return to the originating view. Open again and verify both values.
- Reboot the board and verify the applied settings and resulting AUTO/MANUAL timings.
- Open settings, change a value without Apply, and wait for the **previous effective** MANUAL timeout. Confirm return to AUTO on the originating view, with a fresh AUTO interval; the draft is discarded.
- Verify activity in settings extends the effective MANUAL timeout and settings never participates in automatic rotation.
- On a controlled test build or fault-injection setup, simulate storage initialization and commit errors. The UI must report failure; previous effective values remain active. Never erase the shared NVS partition to recover settings. Test with both normal and invalid persisted records.

The dedicated NVS namespace is `hmi_ui`. The current packed record is version 5. Versions 1 through 4 remain readable. Kconfig defaults are fallbacks for missing or invalid values. The installed sources selector uses the existing solar and battery bits.

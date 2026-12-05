# Navigation settings bench acceptance

This increment introduces the contextual settings shell on every current information view. Only shared navigation timing fields are editable; view-specific settings are added when their features exist.

- Open the gear from Energy and Diagnostics. Confirm the originating view name and MANUAL mode.
- Change AUTO interval (1–3600 s) and MANUAL timeout (1–86400 s); +/-1 and larger step controls clamp at bounds.
- Cancel: return to the originating information view, with both effective timing values unchanged.
- Apply: validate and persist one versioned NVS record before adopting both timing values; return to the originating view. Open again and verify both values.
- Reboot the board and verify the applied settings and resulting AUTO/MANUAL timings.
- Open settings, change a value without Apply, and wait for the **previous effective** MANUAL timeout. Confirm return to AUTO on the originating view, with a fresh AUTO interval; the draft is discarded.
- Verify activity in settings extends the effective MANUAL timeout and settings never participates in automatic rotation.
- On a controlled test build or fault-injection setup, simulate storage initialization and commit errors. The UI must report failure; previous effective values remain active. Never erase the shared NVS partition to recover settings. Test with both normal and invalid persisted records.

The dedicated NVS namespace is hmi_ui, with one u64 navigation key (version 1). Kconfig defaults are fallback values, not overrides of valid persisted values. No settings storage test has yet been performed on actual hardware. Brightness, optional battery, per-view settings and final navigation inventory are separate increments. No credentials or equipment commands are exposed.

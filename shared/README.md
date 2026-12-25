# Panel design inputs and communication contracts

The [design snapshot](design/) holds a reviewed copy of the color palette and temperature bands. The HMI validator reads the palette. Run `python .github/check_design.py` to check both inputs against [the lock](design.lock.json). To adopt an update, review the exported JSON and matching lock together. No network download or external credentials are needed. Keep site-specific inputs outside this checkout.

[HMI design proposals](../hmi/docs/design/README.md) remain the visual reference. The panel owns its rendering, firmware and transport contracts.

## Communication contracts

- schemas/energy_snapshot.v1.schema.json and fixtures/energy/v1/: read-only energy snapshot contract and its shared fixtures.
- schemas/energy_update.v1.schema.json and fixtures/energy/update_v1/: live energy update contract, the single MQTT message the HMI receives (#104).
- config/energy_source_mapping.v1.json: energy source mapping; placeholders until each source is verified on site.

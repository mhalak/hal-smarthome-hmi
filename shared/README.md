# Shared design system

Canonical platform-neutral resources consumed by both products at build time (currently HA; HMI firmware consumer is not yet implemented). The approved HMI designs remain the visual reference in [HMI design proposals](../hmi/docs/design/README.md).

- design/colors.json: initial HMI reference palette transcribed from Energy Overview V3.
- design/climate-bands.json: canonical thermal thresholds, room fills, readable text and house mask colors; eight temperature bands plus no data.
- Building-specific data (floor plans, zones, overview artwork, simulated temperatures, entity bindings) is NOT shared design: it lives in a [site profile](../examples/site/README.md), never in this directory.
- schemas/energy_snapshot.v1.schema.json and fixtures/energy/v1/: read-only energy snapshot contract and its shared fixtures.
- schemas/energy_update.v1.schema.json and fixtures/energy/update_v1/: live energy update contract, the single MQTT message the HMI receives (#104).
- config/energy_source_mapping.v1.json: energy source mapping; placeholders until each source is verified on site.
- icons/: future shared source resources.

Do not duplicate canonical tokens in product source; generate or consume platform-specific forms. Product-specific layouts and renderer implementations remain in each product. Never publish the private geometry or generated assets on unauthenticated public endpoints.

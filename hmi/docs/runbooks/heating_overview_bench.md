# Heating, DHW & Ventilation bench acceptance

Read-only first increment. Production starts with missing readings. Bench values and zone names are synthetic, clearly marked SIMULATION - NOT LIVE.

- Navigate Energy -> Water -> Heating -> Diagnostics in both AUTO and MANUAL. Verify contextual settings origin.
- Verify distinct heating supply/return, cylinder/target, modulation unit, operating mode and reported COP scope. COP is not inferred from power or temperature difference and is suppressed outside heating/DHW.
- Next case cycles complete indoor data with heating, then idle with valid zero modulation, stale supply, partial zones and unavailable ventilation, then entirely unavailable. Confirm the defrost count is unknown unless separately verified; the second scenario demonstrates a verified zero count with unavailable modulation history.
- Chart shows a fixed 24-hour window, hourly modulation and separate defrost strip: yellow observed defrost, gray confirmed no defrost, dark unknown. Gaps are not zero. Check labels/legibility.
- Tap indoor summary: verify the same equal-weight average, valid/total unique zone coverage and floor-grouped details; unknown zones show --. Back, navigation, settings and AUTO timeout return to normal view. No fabricated production floor-plan or house silhouette.
- Verify distinct cleaning and replacement dates; no service recording or device commands.
- Inspect actual 800x480 layout, scrolling, touch and reboot behavior; record artifact digest and candidate SHA.

Pending: actual telemetry/source definitions, common zone provider to be reused by VRF, verified floor-plan assets/mapping, configurable history windows and timestamp aggregation, ventilation service workflow and persistent history. No equipment control.

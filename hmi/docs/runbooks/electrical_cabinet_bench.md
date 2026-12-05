# Electrical Cabinet — read-only bench acceptance

First increment of Screen 05; no equipment controls or network integration.
All fixture IDs, mappings, temperatures and meter readings are synthetic.
Production starts with unavailable inventory and readings. The UI accepts an immutable validated inventory snapshot and separate telemetry from a future data owner. That owner retains their lifetime until replacement; rendering is on the LVGL thread only. No live spreadsheet synchronization or cache persistence is implemented.

## Acceptance

- Navigate from Energy through Water, Heating, VRF, Cabinet and Diagnostics in bench mode; production default hides VRF (five pages). Cabinet is read-only in AUTO and MANUAL. Verify navigation, Settings and inactivity while the search keyboard or a meter detail is open.
- Scenario 1: sample inventory; temperature 28.6 C, connected gateway, explicitly unverified BENCH revision. Search R150, X150 and coffee. Exact matches precede partial matches; multiple matches stay separate. Cycle type filter, enter names and identifiers using the keyboard, scroll results and page through all results. Long labels may be shortened in result buttons; complete labels appear in detail. ASCII case folding; non-ASCII bytes are literal.
- R150 has two downstream loads. Verify both documented paths with explicit phase, FID, breaker, direct M 1 meter and relay. Relay feedback is ON; no command controls exist. Select any asset in the path to inspect all of its paths.
- X 2 has explicitly absent relay and meter; no fictitious meter or relay node. X 3 has unknown RCD/relay, three-phase supply and an unverified CT meter annotation at the measured conductor point (not series wiring).
- Select M 1: shared scope and two paths, measured W/V/A/kWh, no inference of individual load consumption. Select M 2: valid zero W and A, not missing. Back returns to the previous selection. Meter detail is read-only and not a separate AUTO page.
- Scenario 2: disconnected gateway, stale cabinet temperature and relay feedback, stale active power, unavailable other readings and valid cumulative energy if reported. The retained inventory is explicitly unverified. No stale ON or false numeric zeros.
- Scenario 3: no inventory, no telemetry. No sample wiring is shown. Production cannot display simulated input.
- Check keyboard height, clipping, touch targets, scroll and memory on 800x480; alternate viewport acceptance remains pending. Record candidate SHA and artifact digest.

## Remaining integration

Authoritative spreadsheet export/schema, revision age/freshness and atomic validated cache, canonical transport-independent live feed, real cabinet sensor and branch meter assignments, complete graphical topology layout, per-phase metrics/history, and long-name/large-inventory performance on hardware. The current view uses ordered vertical connection cards and an inline CT association rather than the final horizontal V2 artwork. Manual commands require separate approved authorization, interlocks, verified mappings and feedback semantics. No equipment command implementation, flash or deployment.

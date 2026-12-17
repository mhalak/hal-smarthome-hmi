# Water & Maintenance bench acceptance

Candidate is read-only and follows the accepted V3 structure, not pixel-perfect artwork. Production starts with unknown data; bench scenarios are synthetic and visibly labeled.

- Navigate Energy -> Water -> Diagnostics and back; AUTO cycles the three registered views. Open Water settings and cancel to the originating view.
- Verify pipeline order: regulator, valve, meter, Filter 1, Filter 2, Filter 3, softener, house. Tap every node; details identify the asset and display available readings. No control, service reset or write is issued. Verify the dimmed overview stays visible behind the popup. Check every filter row, check scrollable overflow, and verify live leak alerts in the popup. Close or tap outside to dismiss without selecting another component. Manual navigation, settings and AUTO timeout also dismiss the popup.
- Bench Next case cycles flow 4.80 L/min, dry sensors and verified-open valve; zero flow with command-only closed valve, mixed dry/unknown/wet sensors and an incomplete filter criterion; then entirely missing data, then verified closed with zero flow. Only the last case greys the pipe, meter, filters, softener and house after the valve. Check that alerts stay visible and the next case restores colour. Flow arrows only when a valid positive measurement exists. Zero is not missing.
- Verify visible WET summary even when Laundry is off-screen; scroll to inspect every sensor. No missing sensor is represented as dry.
- Check normal / warning at 80% / critical at 95% / overdue at 100%; host tests cover exact thresholds, missing enabled criteria, invalid flow and commanded-only valve. Unknown criterion cannot produce normal; known exceeded limit remains a lower-bound warning with incomplete marker.
- Check individual filter detail, full cartridge label, service date, enabled criteria, usage/limits and read-only log. Production must not show sample data. Replace filter and Add 20 kg salt must be disabled and must not send events. Confirm independent volume and age colours, micro signs on supported cartridges and stale data clearing with a popup open.
- Record screenshots, touch/scroll, typography/clipping, exact candidate SHA and artifact digest.

Pending work includes real maintenance history, a durable service protocol and filter settings. Existing independent SmartHome water protection is not changed.

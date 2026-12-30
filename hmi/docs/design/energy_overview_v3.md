# Energy Overview — design proposal V3

## Current panel design

The fixed four-position layout supersedes the adaptive V3 sketches below. Solar and grid join the battery axis at equal distances from the house centreline. The equipment settings determine participation in telemetry. Absent devices remain grey and stationary. A configured source with no reading keeps its status. A valid zero retains the normal equipment colour and has no chevron. Grid and battery captions give the direction of active power. The chart retains signed readings.

The shared header shows labelled illustrations in 80 px slots. The selected frame uses the page accent. Use the [LVGL host preview](../../preview/README.md) for current images. To regenerate the checked-in ARGB8888 icons, make @resvg/resvg-js 2.6.2 available to Node and run `node hmi/assets/dashboard_icons.cjs` from the repository root. Firmware builds require neither Node nor an SVG decoder.

## Historical proposal

**Status:** user-approved visual direction; reference proposal for future GUI implementation, not a final pixel-perfect specification or firmware. Reference viewport: 800 × 480 landscape. All values in the drawings are illustrative, not live measurements.

![Energy Overview V3 with battery](../../assets/design/energy_overview_v3_battery.svg)

![Energy Overview V3 without battery](../../assets/design/energy_overview_v3_no_battery.svg)

## Design direction

Dark high-contrast industrial dashboard inspired by the previously discussed [EnerLens energy flow](https://community.home-assistant.io/t/custom-card-enerlens-energy-flow-card-that-breaks-down-what-your-house-is-using/1027233). Original recreated SVG snapshots of the accepted chat prototype, not copied EnerLens assets. Reuse the design language for other screens.

- Shared header: previous/next arrows, Wi-Fi signal, MQTT icon, Zagreb clock, page tabs, AUTO/MANUAL indicator and settings gear.
- Top left: energy flow, all nodes circular; solar, grid, house and optional stationary battery; directional connections via a shared bus junction, no arrow when idle. Battery disabled by default until installed. Reclaim space when disabled.
- House node: segmented consumer ring linked by color to dynamic consumer list on the right. Use a residual Other category only if the measurement boundaries are valid and monitored loads do not overlap. If totals disagree or are unknown, do not invent residuals or normalize erroneous readings into a plausible chart.
- No live power telemetry: keep Solar, Grid and House visible in muted colors with `-- kW` and per-node quality captions (`NOT SET` when a binding is absent); show `NO LIVE DATA` above the flow. The optional battery remains hidden unless installed. Missing values must never be represented as zero, and no directional arrows or colored consumer segments are shown without valid data. For valid nonzero power, a moving marker follows each active connection in the measured direction. Constant motion speed is informational, not a power scale; unavailable/zero links stay still. The shared junction connection remains present when PV is unbound.
- Top right: a kW | A toggle chooses the card and the chart. kW: CONSUMERS, rows with matching color indicators, name, current kW and proportional bars, largest first (unavailable readings after valid ones, the residual Other last); the house ring segments follow the same order; the chart shows power. A: PHASES, L1 to L3 rows (phase colour dot, value, share of the fuse, proportional bar: amber above 80 %, red above 100 %), imbalance and fuse lines; the chart shows the three phase currents with a dashed fuse line.
- Bottom: full-width rolling last-24-hours chart on the same screen, with solar, house and signed grid power, zero baseline and consistent series colors. No battery history required yet.
- Footer: compact daily PV/house energy and VT/NT counters. Exact period and source for tariff counters TBD.
- Proposed signs: grid positive import, negative export; battery positive discharge, negative charge. Example in battery-enabled snapshot: 5.0 - 1.0 - 1.5 = 2.5 kW house load. Disabled snapshot: 5.0 - 2.5 = 2.5 kW.
- Reference theme: background #10171F, header #202B37, cards #151E28, borders #344251, near-white text, muted secondary labels. Solar #EDC35B, house #49BDE9, grid #65D2A7, battery #A6A0FA. Warning yellow and fault red are reserved for clearly labeled states; exact global semantic colors TBD.
- Graphical components should be reusable in LVGL or the selected GUI framework, with resolution-independent layout and centrally configured typography. Drawings are 800 × 480 snapshots, not fixed-coordinate implementation requirements.
- Directional motion/animation, touch target dimensions, typography, responsive layout and graphics performance require prototype validation on actual hardware. Chart refresh every five minutes was suggested, not approved as a requirement. Historical data should come from the server/gateway, not fabricated locally.

## Requirements and open points

See [Energy Overview requirements](../requirements/energy_overview_requirements.md) (including HMI-ENG-010, 013–017) and [shared GUI requirements](../requirements/gui_requirements.md). The accepted visual direction does not resolve telemetry availability, final color/typography tokens, exact settings layout, transport or tariff-counter semantics. Reference artwork is a static reconstruction of the prior interactive concept; it does not execute the simulation.

### Live chart interaction

The firmware uses orange for Solar (#FF993E), blue for Grid (#49BDE9) and
green for House (#65D2A7) in the legend, curves and power paths. The original
SVGs show the earlier palette. Tap a legend item to emphasize that trace.
Its fill fades toward zero, including negative Grid export. Tap again to
restore all three lines. Phase mode offers the same interaction for L1–L3.

The curve passes through every valid bucket without overshooting its
neighbours. Display transitions take 400 ms. A 75-second slot moves the
hourly window by one point, the six-hour window by 1/6 of a point and the
daily window by 1/24. The scale adjusts to the new range during the same
transition. A view change or clock discontinuity selects the new data
immediately. History, sample weights and outage intervals stay unchanged.

Live power digits can animate after one second of regular animation ticks
with at least 20% idle time in the LVGL timer handler. A late tick, low idle
time, missing or delayed readings, zero or a direction change shows the
target immediately. These checks measure GUI headroom. Verify frame pacing
and touch response on the panel with all three traces before deployment.

### Signal quality on the live chart

The one-second sampler records up to 192 intervals across Solar, House, Grid and
L1–L3. Missing or unbound sources do not trigger outages. A phase must have
supplied a valid current in this boot since its last omission before a stale
reading can start an OFFLINE interval. This includes 0 A. A missing reading
can close a previous interval without confirming recovery. Invalid readings
remain visible even before the first measurement.
OFFLINE and INVALID share a red background band behind the grid and average.
Only the affected trace breaks. The first good reading is visible again.
The fill spans at least two pixels, without extending the data mask.
Tap a band to inspect its status, time and duration and cycle through
overlapping events. The plot has no vertical boundary lines or captions.
Times use UTC when synchronized and uptime otherwise. Stale quality alone
cannot distinguish transport loss from a timeout. Events between samples can
be missed.

The orange dashed reference follows the selected hour, six hours or 24 hours.
A two-decimal tag points at the line from the Y axis. It draws over the
tick labels without removing them, including the zero tick.
In kW, House AVG uses house consumption alone. In A, Phase AVG is the mean
current per measured phase. The red fuse limit remains a separate reference.
Each valid 75-second slot contributes once per measured series, including
the current slot's running mean. Buckets retain their valid slot counts so
sparse intervals receive less weight than full intervals. A measured zero
counts. Without measurements the line, tag and legend entry disappear.

The existing 15-minute UTC checkpoint includes a separate checksummed trailer.
Older charts load without events. Open intervals are capped at checkpoint time
on restore, with recovery unconfirmed. Recent unsaved changes can be lost.

# Energy Overview — design proposal V3

**Status:** user-approved visual direction; reference proposal for future GUI implementation, not a final pixel-perfect specification or firmware. Reference viewport: 800 × 480 landscape. All values in the drawings are illustrative, not live measurements.

![Energy Overview V3 with battery](../../assets/design/energy_overview_v3_battery.svg)

![Energy Overview V3 without battery](../../assets/design/energy_overview_v3_no_battery.svg)

## Design direction

Dark high-contrast industrial dashboard inspired by the previously discussed [EnerLens energy flow](https://community.home-assistant.io/t/custom-card-enerlens-energy-flow-card-that-breaks-down-what-your-house-is-using/1027233). Original recreated SVG snapshots of the accepted chat prototype, not copied EnerLens assets. Reuse the design language for other screens.

- Shared header: previous/next arrows, screen title, AUTO/MANUAL indicator, page count, settings gear.
- Top left: energy flow, all nodes circular; solar, grid, house and optional stationary battery; directional connections via a shared bus junction, no arrow when idle. Battery disabled by default until installed. Reclaim space when disabled.
- House node: segmented consumer ring linked by color to dynamic consumer list on the right. Use a residual Other category only if the measurement boundaries are valid and monitored loads do not overlap. If totals disagree or are unknown, do not invent residuals or normalize erroneous readings into a plausible chart.
- Top right: dynamic consumer rows with matching color indicators, name, current kW and proportional bars; overflow strategy TBD.
- Bottom: full-width rolling last-24-hours chart on the same screen, with solar, house and signed grid power, zero baseline and consistent series colors. No battery history required yet.
- Footer: compact daily PV/house energy and VT/NT counters. Exact period and source for tariff counters TBD.
- Proposed signs: grid positive import, negative export; battery positive discharge, negative charge. Example in battery-enabled snapshot: 5.0 - 1.0 - 1.5 = 2.5 kW house load. Disabled snapshot: 5.0 - 2.5 = 2.5 kW.
- Reference theme: background #10171F, header #202B37, cards #151E28, borders #344251, near-white text, muted secondary labels. Solar #EDC35B, house #49BDE9, grid #65D2A7, battery #A6A0FA. Warning yellow and fault red are reserved for clearly labeled states; exact global semantic colors TBD.
- Graphical components should be reusable in LVGL or the selected GUI framework, with resolution-independent layout and centrally configured typography. Drawings are 800 × 480 snapshots, not fixed-coordinate implementation requirements.
- Directional motion/animation, touch target dimensions, typography, responsive layout and graphics performance require prototype validation on actual hardware. Chart refresh every five minutes was suggested, not approved as a requirement. Historical data should come from the server/gateway, not fabricated locally.

## Requirements and open points

See [Energy Overview requirements](../requirements/energy_overview_requirements.md) (including HMI-ENG-010, 013–017) and [shared GUI requirements](../requirements/gui_requirements.md). The accepted visual direction does not resolve telemetry availability, final color/typography tokens, exact settings layout, transport or tariff-counter semantics. Reference artwork is a static reconstruction of the prior interactive concept; it does not execute the simulation.

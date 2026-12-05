# Water & Maintenance — design proposal V2

**Status:** user-approved visual direction, not a final pixel-perfect design or implemented GUI. Reference viewport: 800 × 480 landscape. All readings, dates, statuses and service limits in the preview are illustrative.

![Water & Maintenance V2](../../assets/design/water_maintenance_v2.svg)

## Layout and visual language

Use the shared dark industrial design from [Energy Overview V3](energy_overview_v3.md): background #10171F, header/footer #202B37, cards #151E28, outlines #344251, near-white primary typography and muted labels. Water uses cyan #49BDE9; normal status green #65D2A7, warning yellow #EDC35B, critical service red #EF535C. Colors are accompanied by state text.

- Header: shared left/right navigation, title, AUTO/MANUAL indicator, page number and settings gear.
- Upper section: a horizontal pipeline diagram for the synthetic reference water installation, **main valve → water meter → Filter 1 → Filter 2 → Filter 3 → softener → house**, in that exact order. The compact circular graphical nodes show icons and key state/measurement, connected by a cyan pipe with directional indicators. The flow is a process diagram, not an assertion of physical water availability or water quality.
- Use motion/directional flow indicators only when valid measured forward flow is present; no motion at valid zero flow. Unknown/stale measurements or inconsistent valve/flow indications must be distinguishable and must not imply that the system is healthy. Actual animation and performance are pending hardware validation. A closed/unknown valve is not proof of isolation.
- Lower left: current flow, lifetime meter reading, month consumption, leak status. Include available valve state in the pipeline node, with expanded status in its details.
- Lower center: independent service life indicators for three filters, with percentages, progress bars, service limits/details and individual replacement actions. Yellow from 80%, red from 95%; distinguish actual filter blockage from estimated service life.
- Lower right: compact maintenance history, latest salt refill and Add Salt action.
- Footer: compact daily volume (if available), maintenance warning summary, communication status.
- Keep the configuration icon consistent with the other screens; support adaptive layout rather than stretching a fixed raster. Additional or renamed filter assets must not require changing common GUI components; exact overflow and topology configuration mechanism are open.

## Interactive node details

All pipeline nodes are touch targets for context-specific details. A tap selects/opens details, never directly actuates equipment or resets a service counter.

| Node | Candidate detail / action |
| --- | --- |
| Main valve | Reported valve status, feedback quality and leak-protection context. Read-only. |
| Water meter | Current flow, cumulative reading, and monthly use. |
| Filter 1 / 2 / 3 | Individual life estimate, limit(s), last replacement, confirmed replacement-record action. |
| Softener | Available operating status, latest salt refill, amount/date entry and history. |
| House | Summary of measured water flow and leak status, without claiming supply availability from topology alone. |

Details and maintenance dialogs follow shared GUI MANUAL/inactivity behavior; confirm and durably acknowledge service changes before reporting success. No valve or softener operating command is introduced by this design.

## Open implementation details

Exact typography, hit targets, node details layout, pipe animation, filter names/types, maintenance config, persistence/HA event ownership and offline behavior remain to be finalized. The static SVG captures a proposed arrangement of the approved design direction; it is not executable UI code or a verified hardware rendering.

See [Water & Maintenance requirements](../requirements/water_maintenance_requirements.md) and [shared GUI requirements](../requirements/gui_requirements.md).

## Follow-up design refinement — pending revised artwork

- Retain stylized technical icons in the circular overview nodes; do not switch the overview to photorealistic product images. Optional product imagery in expanded details is a candidate only.
- Filter replacement cartridge model/part designation should be easily identifiable from the physical cartridge marking. Candidate: place short model text above the node, or replace the generic Filter 1/2/3 display label with the model while preserving the stable filter ID/position and full designation in details. Final choice remains open. The illustrative artwork above predates this refinement.
- User requested individual DRY/WET states for all leak sensors. Candidate revision: compact named sensor panel in the lower area, with green DRY, red WET, muted/amber UNKNOWN or UNAVAILABLE, and a prominent aggregate alarm/count. Keep all sensors accessible via adaptive list/overflow; a wet sensor must never disappear from the overview alarm summary due to clipping. Prioritize wet states in the summary without unexpectedly moving the user's selected row. Show names/locations and status rather than adding leak sensors to the physical water supply pipeline. Actual sensor count, locations, availability of independent states, and exact panel arrangement are not yet verified. No leak-protection actuation or reset is introduced.

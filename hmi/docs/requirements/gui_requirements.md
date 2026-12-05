# GUI requirements — display, scaling and navigation

Status: Initial requirements baseline; open design decisions are listed separately.
Scope: Shared GUI behavior across all information views. Individual view content and visual design will be specified separately.

## User story

As a person standing in front of the electrical cabinet, I want a single touchscreen that automatically cycles through household information views at a reduced backlight level, while allowing me to select a view immediately and keep it visible long enough to read it. I want the GUI to be configurable for different display resolutions, so that a larger usable viewport can show more information rather than merely magnifying the same content.

## Functional and non-functional requirements

“Shall” denotes a requirement. Proposed identifiers and implementation examples are not final configuration API contracts.

| ID | Requirement | Verification |
| --- | --- | --- |
| HMI-GUI-001 | The HMI shall use one physical touchscreen displaying one logical information view at a time. | Inspect and demonstrate with multiple views. |
| HMI-GUI-002 | The initial display target shall be a 7-inch touchscreen with a native resolution of 800 × 480 pixels in landscape orientation. | Demonstrate on the target display. |
| HMI-GUI-003 | The GUI shall support configurable viewport width and height independently of the view implementations. A different supported display shall not require redesigning every view. | Run the GUI at the reference resolution and at another supported resolution. |
| HMI-GUI-004 | The GUI shall define reusable, centrally controlled logical sizing tokens for typography and other shared visual elements, instead of scattering fixed pixel sizes throughout individual views. | Inspect GUI theme and view code. |
| HMI-GUI-005 | Typography shall be based on a configurable normal-text size (initial logical reference: 15) and named styles including Heading 1, Heading 2 and Heading 3, defined relative to that base using configurable offsets. | Change the base size and offsets and verify that corresponding text styles update consistently. |
| HMI-GUI-006 | The layout shall adapt to the available viewport and effective logical scale, making additional viewport space available for additional content where appropriate rather than uniformly enlarging a fixed 800 × 480 canvas. | At unchanged scale, increase the viewport and verify increased usable content area and correctly reflowed layouts. |
| HMI-GUI-007 | Each information view shall expose clearly recognizable, touch-operable left and right navigation arrows with consistent placement and behavior across views. | Verify both controls on every view. |
| HMI-GUI-008 | Activating the left/right arrow shall select the previous/next logical information view respectively and display it immediately, subject to normal rendering latency. | Activate arrows from multiple views in both operating modes. |
| HMI-GUI-009 | The HMI shall support two navigation operating modes: AUTO and MANUAL. | Exercise both modes and transitions. |
| HMI-GUI-010 | In AUTO mode, the HMI shall use reduced display backlight brightness and shall automatically advance through information views at a configurable interval (default: 30 seconds). | Measure backlight setting and view advancement at default and alternative intervals. |
| HMI-GUI-011 | Activating a navigation arrow while in AUTO mode shall immediately select the requested view and switch the HMI to MANUAL mode. | Test left and right arrows during AUTO. |
| HMI-GUI-012 | While in MANUAL mode, automatic view advancement shall be suspended; the selected view shall remain visible until the user selects another view or the inactivity timeout expires. Live data may continue updating independently of navigation. | Wait longer than the auto interval but shorter than the inactivity timeout and verify the selected view remains visible. |
| HMI-GUI-013 | The MANUAL inactivity timeout shall be configurable and default to 10 minutes (600 seconds), measured from the most recent user input. Each user input while in MANUAL shall restart this inactivity timer without requiring a mode change. | Apply repeated user input before expiry and verify the full timeout is measured from the last input, not the first. |
| HMI-GUI-014 | When the MANUAL inactivity timeout expires, the HMI shall automatically return to AUTO mode, restore reduced AUTO backlight behavior and resume automatic view advancement. | Allow the inactivity timer to expire and verify mode, backlight and resumed navigation. |
| HMI-GUI-015 | The AUTO view interval and MANUAL inactivity timeout shall be independently configurable; their default values shall not be hard-coded in per-view code. | Change each timing setting independently and confirm the other is unaffected. |
| HMI-GUI-016 | Every information view shall expose a small, recognizable touchscreen settings (gear/cog) icon in a consistent corner of the view. The icon shall have a usable touch target even if its visual footprint is small. | Inspect all registered views at 800 × 480 and another supported viewport; activate the icon on each view. |
| HMI-GUI-017 | Activating the settings icon shall open a separate settings view associated with the current information view. The settings view shall expose all user-configurable parameters applicable to that view, subject to any applicable authorization or safety restrictions. Settings shall not be mixed into the normal information layout. | Open settings from each information view and verify that the applicable configuration is accessible, without exposing unrelated or restricted controls. |
| HMI-GUI-018 | Settings shall be editable through touchscreen controls appropriate to each parameter type, with units, allowed values and current configuration displayed where applicable. Invalid configuration shall not be applied. | Edit representative numerical, boolean and selection settings; reject out-of-range or inconsistent values. |
| HMI-GUI-019 | Opening a settings view shall suspend automatic rotation and enter or remain in MANUAL mode. User input within settings shall restart the common inactivity timer. Settings views shall not be entries in normal AUTO rotation. | Open settings from AUTO and MANUAL, wait through an auto interval and interact before the inactivity deadline. |
| HMI-GUI-020 | The settings workflow shall provide a means to return to its originating information view. Changes shall be explicitly applied or discarded; merely opening, leaving or timing out of settings shall not silently apply unconfirmed changes. The default inactivity behavior shall return to information views and resume AUTO; unsaved changes must not be applied by that transition. | Edit and cancel, edit and apply, and let inactivity expire with unsaved changes; verify correct navigation and configuration. |
| HMI-GUI-021 | Successfully applied settings shall update the relevant effective configuration, be retained by the designated configuration owner across normal restarts, and expose a clear failure state if application or persistence fails. | Apply a setting, verify effect and restart persistence; simulate storage/backend failure. |
| HMI-GUI-022 | Text labels, values, icons, diagrams and interactive controls shall remain readable without unintended overlap or clipping at supported viewports and text scales. Layout shall reserve sufficient space for dynamic content; use wrapping, controlled truncation with full details accessible, or adaptive reflow as needed. Intentional text inside graphical containers is allowed when legible. | Exercise every view and detail dialog at reference and alternative viewports with long labels, extreme values, dynamic states and changed typography; inspect for collisions and clipped controls. |

| HMI-GUI-023 | The common information-view header shall display a compact ordered sequence of recognizable screen icons, with the current view visually distinguished, so the user can identify the current, preceding and following views when navigating left/right. The displayed order shall follow the effective navigation order and clearly handle disabled views. | Navigate through all five initial views and verify active highlighting, correct icon order and behavior when a view is disabled. |

## GUI sizing model

The following is a conceptual design, not a finalized rendering API.

- Logical units are internal GUI design values; they are not physical millimetres, points or necessarily pixels.
- Normal text has an initial reference value of 15 logical units.
- Heading 1 = base + delta_H1; Heading 2 = base + delta_H2; Heading 3 = base + delta_H3.
- Exact heading offsets, other typography levels, spacing, icons, arrow hit areas and other token values will be selected during GUI design.
- A central display/theme configuration resolves logical sizes to renderer dimensions. Font and element sizes must remain readable and touch targets usable.
- Viewport dimensions and effective scale are distinct inputs. Do not simply multiply every size by the ratio of the new display resolution to 800 × 480. At equal effective scale, a larger viewport should permit more content; display density or user readability may require a different scale on physically different hardware.
- Use adaptive layouts (available space, wrapping, flexible grids/containers); avoid a uniformly stretched fixed-size bitmap-style UI. The renderer/driver must support the actual target display's native resolution and touch coordinate mapping.

Illustrative configuration (names are provisional):

```yaml
display:
  width: 800
  height: 480
  ui_scale: 1.0 # Proposed reference scale; mapping to physical pixels is renderer-dependent
theme:
  typography:
    normal: 15
    # Heading offsets TBD
navigation:
  auto_interval_s: 30
  manual_inactivity_timeout_s: 600
  # AUTO and MANUAL brightness levels TBD
```

## Navigation state model

| Current mode | Event | Action | Next mode |
| --- | --- | --- | --- |
| AUTO | Auto interval elapsed | Advance to next view | AUTO |
| AUTO | Left/right arrow | Select previous/next view; start inactivity timer | MANUAL |
| AUTO | Settings gear | Open settings for the current view; start inactivity timer | MANUAL |
| MANUAL | Left/right arrow | Select previous/next view; restart inactivity timer | MANUAL |
| MANUAL | Other user input | Restart inactivity timer; apply the control's normal action if applicable | MANUAL |
| MANUAL | Settings gear / settings interaction | Open or interact with the current view's settings; restart inactivity timer | MANUAL |
| MANUAL | Auto interval elapsed | No automatic view change | MANUAL |
| MANUAL | Inactivity timeout elapsed | Close settings if open without applying unconfirmed edits; reduce backlight and resume automatic cycling | AUTO |

Timers should use elapsed monotonic time rather than wall-clock time (implementation recommendation). Periodic data updates and rendering activity are not user inputs and must not keep the device in MANUAL.

## Contextual settings model

The shared GUI shall provide a reusable settings entry point and settings-view framework so individual screens only define their applicable configuration fields and validation/integration behavior. A settings view is a secondary context, not a separate rotating information page.

Illustrative settings (only where the underlying feature is approved):

| Information view | Candidate settings |
| --- | --- |
| Energy Overview | Consumer selection/order, optional measurements, trend options if implemented. |
| Water & Maintenance | Filter-specific time and volume service limits, and applicable maintenance options. |
| Heating, DHW & HVAC | Enabled telemetry/sections, ventilation maintenance intervals if adopted. |
| Electrical Cabinet / Manual Control | Inventory refresh or display/search preferences where configurable; command authorization and protection remain enforced by the approved command authority. |

Shared/global options (e.g. AUTO interval, MANUAL inactivity timeout, brightness, UI scale) should be accessible through a common settings section or link; exact access placement and ownership are TBD. Hardware-native display dimensions are not arbitrary user-editable values; support only valid combinations for the installed display/driver. Settings must not expose credentials, unrestricted raw relay writes or a bypass of equipment protection. The per-view parameter lists, configuration owners and access rights are to be finalized as individual features are specified.

Proposed common controls: gear icon in a consistent upper-right header location without displacing the navigation arrow; separate settings screen with title, grouped fields, Back/Cancel and Apply/Save. Use a configuration schema/registry with parameter types, constraints, defaults and scope as an implementation candidate. Backend-owned changes must await the approved acknowledgment/persistence path; do not report success on a transport acknowledgment alone.

## Acceptance scenarios

1. Reference display: the 800 × 480 GUI exposes both navigation arrows and a legible information view.
2. Adaptive resolution: at a larger supported viewport (e.g. 1024 × 600 in a simulator), keeping the effective UI scale unchanged, the layout can use the extra space for content rather than simply magnifying the reference GUI.
3. AUTO: with default settings and no interaction, views advance every 30 seconds with reduced backlight.
4. AUTO to MANUAL: pressing either arrow changes the view immediately; no automatic navigation occurs at subsequent 30-second ticks while in MANUAL.
5. Inactivity extension: after entering MANUAL, a further user input at minute 9 restarts the timeout; the HMI must not resume AUTO at minute 10 from the initial input, but after 10 minutes from the later input.
6. Return to AUTO: after 600 seconds without further user input, reduced AUTO brightness and automatic cycling resume.
7. Configuration: repeat timing checks with non-default intervals; confirm settings are independent. A data refresh must not extend the MANUAL inactivity timer.

8. Contextual settings: every information view opens its own settings via the gear, shows all applicable user-editable options, and returns to its originating view.
9. While editing settings, automatic rotation is suspended; each user input extends MANUAL inactivity. An inactivity timeout leaves no unconfirmed applied changes and resumes AUTO.
10. Apply valid settings and verify persistence, reject invalid settings, and simulate a backend apply/save failure. Confirm that restricted settings cannot bypass authorization or equipment protection.

## Open design decisions (not approved requirements)

- Final navigation arrow styling, size, location, persistent shared header/footer, and exact icon-strip styling, disabled-view representation and whether to retain an additional numeric page indicator. Direct touch navigation via screen icons is a candidate, not yet approved.
- Exact heading offsets and component design tokens; scaling policy for different panel sizes/densities and optional user scale adjustment.
- Actual AUTO brightness and MANUAL brightness (proposal: brighter on interaction); whether both brightness levels are configurable and how brightness transitions occur.
- Startup mode and initial view (proposal: AUTO on first/default startup).
- First/last view behavior (proposal: circular wrap-around in both directions), ordering/enabling views and automatic inclusion/exclusion rules.
- Timer restart on returning to AUTO (proposal: keep the selected view, start a fresh full auto interval, then advance); simultaneous input/timeout ordering (proposal: user input wins).
- Which non-navigation touch events other than the settings gear are recognized as user input, and whether other controls in AUTO should enter MANUAL, if added later.
- Exact gear corner, settings layout, global settings entry point, per-field apply/cancel interaction, configuration storage/ownership and authorization model; supported alternative hardware resolutions and orientation.
- Individual view content, data model, alerts and visual designs are out of scope for this initial shared GUI requirements document.

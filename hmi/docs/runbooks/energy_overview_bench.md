# Energy Overview bench acceptance

Use the 800 × 480 native LVGL preview as the visual reference. The shared 43 px header shows every enabled dashboard name. The selected frame uses the page accent. Verify the fixed junction, consumer ring, kW/A switch, history and daily counters.

## Build the isolated bench variant

From the repository root, with the locked ESP-IDF 5.5.6 environment:

```sh
idf.py -C hmi/firmware -B build-bench -D SDKCONFIG=sdkconfig.bench -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.bench.defaults' set-target esp32s3
idf.py -C hmi/firmware -B build-bench -D SDKCONFIG=sdkconfig.bench -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.bench.defaults' build
```

On PowerShell the same quoted semicolon-separated argument must be passed as a single string. A fresh SDKCONFIG path avoids carrying a simulator flag between variants. Record revision, binary digest and build config. Do not deploy the bench variant to the electrical cabinet. Restore the known-good image if boot/display/touch regresses.

## Physical acceptance

- At cold boot verify the Energy page, its selected border and the bench SIMULATION - NOT LIVE marker beside the chart title.
- In **Energy settings → Installed sources**, try **Grid only**, **Grid + solar**, **Grid + battery** and **Grid + solar + battery**. Apply and reboot. Both icons stay visible. Absent equipment stays grey with **Not installed** and no arrows. Solar has no series or day value when absent. Check that unavailable installed equipment still has a distinct status.
- Check **Grid connection limit** and reboot retention. Chevron density increases with load, subject to a minimum density for each active span.
- With both installed, tap the flow area through the four bench cases.
  1. Solar produces 5 kW. The grid exports 1 kW, the battery charges at 1.5 kW and the house consumes 2.5 kW.
  2. The grid exports 2.5 kW. The installed battery has no data and no flow.
  3. Solar shows 0.00 kW. The grid imports 0.70 kW and storage supplies 1.80 kW.
  4. Check amber OFFLINE for solar, red INVALID for grid and a dashed house ring with NO DATA. Check the phase view and missing daily values.
- kW (default): CONSUMERS, five rows largest first with colored dots, kW values and proportional bars; the house ring shows the same colors in the same order with small gaps, and Other is grey and last.
- Tap **A**: the card becomes PHASES, L1 to L3 with current, share of the fuse (`Fuse 3 x 25 A`) and a bar in the phase colour (L1 orange, L2 pink, L3 green); the chart shows the three phase currents with a dashed red FUSE line and an A scale from zero. Tap **kW** to return to the consumers and the power chart.
- **Energy → Phase fuse** (default 25 A, 6 - 63 A): set 16 A and Apply; the card shows `of 16 A` / `of 3.68 kW` and the fuse line moves. The setting survives a reboot.
- Chart: three lines, labelled axis (8/4/0/-4 kW for the design data), brighter zero line, gap at the missing hour in case 4. Data is synthetic.
- Header: both chevrons reach Diagnostics and return; one tap moves one page; the gear opens settings; the default rotation is Energy (1/3), Cabinet (2/3), Diagnostics (3/3). Water, Heating and VRF are not created or reachable until individually enabled via Kconfig.
- Production build: no flow-card tap action, missing readings, no battery, no history, no consumers and -- counters; no synthetic values.
- Record screenshots/photo if available; check responsiveness and repeat navigation.

## Scope and next integration

The presentation input accepts borrowed arrays of consumers and hourly history slots, consumed synchronously on the LVGL thread. Actual LiveData mapping, history transport/time alignment, battery and day-counter sources and a bold display font are follow-ups. Built-in LVGL Montserrat has no bold weight, so headings render in the medium weight. No network or equipment writes.

## Production data path (snapshot contract v1)

A production build renders the Energy view only from evaluated v1 snapshots: `energy_live_submit()` stores the latest decoded snapshot, and a 1 s LVGL timer evaluates it (`energy_presenter.h`, using the #15 evaluator and the decided defaults: stale after 30 s, 5 s skew, battery absent) and renders the result. Readings therefore turn **Stale** on screen when updates stop, and recover on the next fresh snapshot.

- No producer is wired yet (CommunicationAdapter, #16), so production boots with every reading **Missing**.
- Freshness needs a synchronized UTC clock. Until the clock is set (before 2025-01-01), a received snapshot shows every reading **Invalid**; nothing is guessed.
- House power is never derived on the device until the common AC boundary is verified in the source mapping; missing house power stays **Missing**.
- Host test: `hmi/tests/unit/test_energy_presenter_c.py` runs all shared fixtures through this path.


For startup stack acceptance, retain the serial line `Startup stack: main minimum unused=... bytes of 12288`. Require at least 2048 bytes unused on each cold boot; lower headroom or an absent line is not a confirmed stack pass. Keep the canary enabled.

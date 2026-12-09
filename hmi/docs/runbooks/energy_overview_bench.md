# Energy Overview bench acceptance

The view implements the [Energy Overview V3 design](../design/energy_overview_v3.md): shared 43 px header, circular flow nodes with an optional battery, a top-right card with a kW | A toggle (CONSUMERS with matching ring segments in kW, PHASES in A), 24-hour chart and day-counter footer. It is independent of CommunicationAdapter (#16) and does not read live consumers, history, battery or day counters yet. A production build uses the default config; missing readings remain missing, the battery node stays hidden and no demo history, consumers or counters are displayed.

## Build the isolated bench variant

From the repository root, with the locked ESP-IDF 5.5.6 environment:

```sh
idf.py -C hmi/firmware -B build-bench -D SDKCONFIG=sdkconfig.bench -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.bench.defaults' set-target esp32s3
idf.py -C hmi/firmware -B build-bench -D SDKCONFIG=sdkconfig.bench -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.bench.defaults' build
```

On PowerShell the same quoted semicolon-separated argument must be passed as a single string. A fresh SDKCONFIG path avoids carrying a simulator flag between variants. Record revision, binary digest and build config. Do not deploy the bench variant to the electrical cabinet. Restore the known-good image if boot/display/touch regresses.

## Physical acceptance

- Cold boot: ENERGY OVERVIEW, SIMULATION - NOT LIVE in the footer; compare with the reference SVGs for clipping, overlap and text that leaves a node circle at 800x480.
- Energy settings hide parts the installation does not have. **Solar plant** is Shown by default; set it to Hidden and Apply: the solar node, its link, the Solar chart legend and series and PV TODAY disappear, and the grid node moves to the junction row. With the battery also Hidden, grid connects to the house with one direct link and one arrow, without a junction dot. Restore Shown afterwards.
- The battery node is off by default (HMI-ENG-013). Open the gear on the Energy page, set **Energy → Battery storage** to Shown and Apply; the setting survives a reboot. With it Hidden, every case shows the three-node layout.
- Flow dots move at a constant speed; their density shows the power. **Energy → Grid connection limit** (default 13.2 kW, 1.0 - 100.0 kW in 0.1 kW steps) is the power at which the dots are densest: at half that power they are twice as far apart, and where two flows merge the merged link carries the sum. Very small flows keep a minimum density so they stay visible. Set the limit to the installation's connection rating, Apply, and check that the setting survives a reboot.
- With the battery Shown, tapping the flow card cycles four cases; verify arrows, captions and node borders, then return to the first case:
  1. Charging, battery shown: solar 5.0 kW, grid -1.0 kW GRID • EXPORT (arrow toward grid), battery 72 %, -1.5 kW CHARGING (arrow into battery), house 2.5 kW.
  2. Export, no battery data: the battery node stays visible but muted with a dashed grey ring, -- kW and NO DATA, with no flow (enabled but unavailable is not zero). With the setting Hidden, the battery space is reclaimed: solar 5.0 kW, grid -2.5 kW, larger house ring.
  3. Night: solar 0.0 kW with a muted line and no arrow, grid +0.7 kW GRID • IMPORT (arrow up to the junction), battery +1.8 kW DISCHARGING (arrow down to the junction).
  4. Faults: SOLAR • OFFLINE with an amber ring, GRID • INVALID with a red ring, HOUSE • NO DATA with a dashed grey ring (topic configured, nothing received yet), all -- kW; No consumer data; in A, PHASES shows L1 and L3 --, L2 20.5 A at 82 % with an amber bar, Imbalance --; footer counters --.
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

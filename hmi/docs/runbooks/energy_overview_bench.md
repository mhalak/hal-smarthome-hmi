# Energy Overview bench acceptance

This increment is a **three-node, English UI test candidate**, independent of CommunicationAdapter (#16). It does not read live data yet. A production build uses the default config; missing readings remain missing, and no demo history or consumers are displayed.

## Build the isolated bench variant

From the repository root, with the locked ESP-IDF 5.5.6 environment:

```sh
idf.py -C hmi/firmware -B build-bench -D SDKCONFIG=sdkconfig.bench -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.bench.defaults' set-target esp32s3
idf.py -C hmi/firmware -B build-bench -D SDKCONFIG=sdkconfig.bench -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.bench.defaults' build
```

On PowerShell the same quoted semicolon-separated argument must be passed as a single string. A fresh SDKCONFIG path avoids carrying a simulator flag between variants. Record revision, binary digest and build config. Do not deploy the bench variant to the electrical cabinet. Restore the known-good image if boot/display/touch regresses.

## Physical acceptance

- Cold boot: Energy, prominent SIMULATION - NOT LIVE label; no clipping/overlap at 800x480.
- Next case cycles import (PV 1.80, house 4.30, grid +2.50 kW), export (5.20, 2.20, -3.00 kW), zero exchange (1.20, 1.20, 0.00 kW), missing/stale/invalid; verify directional arrows and distinct states. Return to first scenario.
- Consumer list changes from four entries to two to empty; unavailable ventilation remains --, not 0; scroll if needed.
- Three history lines, visible zero reference, grid above and below zero and gap at the missing sample. History is synthetic and clearly marked Sample history.
- Both navigation arrows reach Diagnostics and return; one tap increments the counter once.
- Production build: no simulator button, missing readings, no history and no consumers; no synthetic values.
- Record screenshots/photo if available; check responsiveness and repeat navigation.

## Scope and next integration

The presentation input accepts borrowed arrays of consumers and hourly history slots, consumed synchronously on the LVGL thread. Actual LiveData mapping, history transport/time alignment, animated flows, battery node/settings and final visual refinement are follow-ups. No network or equipment writes.

## Production data path (snapshot contract v1)

A production build renders the Energy view only from evaluated v1 snapshots: `energy_live_submit()` stores the latest decoded snapshot, and a 1 s LVGL timer evaluates it (`energy_presenter.h`, using the #15 evaluator and the decided defaults: stale after 30 s, 5 s skew, battery absent) and renders the result. Readings therefore turn **Stale** on screen when updates stop, and recover on the next fresh snapshot.

- No producer is wired yet (CommunicationAdapter, #16), so production boots with every reading **Missing**.
- Freshness needs a synchronized UTC clock. Until the clock is set (before 2025-01-01), a received snapshot shows every reading **Invalid**; nothing is guessed.
- House power is never derived on the device until the common AC boundary is verified in the source mapping; missing house power stays **Missing**.
- Host test: `hmi/tests/unit/test_energy_presenter_c.py` runs all shared fixtures through this path.


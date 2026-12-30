# HMI firmware CI

The `.github/workflows/ci-hmi-firmware.yml` workflow builds firmware without flashing a device. The separate `ci-hmi.yml` workflow runs host checks, LVGL previews and [isolated HA service tests](ha-actions.md#offline-validation).

The runner frees disk space before starting the ESP-IDF v5.5.6 Docker image pinned by digest. Record the new digest in the PR when upgrading the toolchain. A build fails if it changes `hmi/firmware/dependencies.lock`.

Changes to the firmware, build checks, Cabinet inputs or workflow trigger builds on PRs and pushes to `main`. Unit test changes also trigger builds on push to `main` for exact-commit artifacts.

| Profile | PR and main | Manual | Firmware and debug artifacts |
| --- | --- | --- | --- |
| bench | yes | yes | yes |
| hwtest | yes | yes | yes |
| live | yes | yes | yes |
| integration | yes | yes | no |
| production | no | yes | yes |

All profiles use `hmi/firmware/partitions.csv` with 8 MiB flash, the default NVS and PHY offsets, a single 4 MiB factory app and no OTA. ESP-IDF checks that the image fits. Summaries include the commit, IDF version, digests and app size. Review artifacts expire after 14 days. Use matching partition tables and flash arguments. Build times and paths can change the image digest.

## Synthetic panel build

`integration` layers `sdkconfig.integration.defaults` over the common defaults. It compiles the valve and DISARM request path, Water service actions, softener regeneration, Cabinet v1 control and area-based backlight policy together. The `live` profile retains its telemetry-only policy.

CI generates a Cabinet index from `shared/fixtures/cabinet/v1/example.json` and mounts it with the unit test routes outside the checkout, read-only. The broker uses the reserved `.invalid` domain. No site inputs or credentials are required. Never flash this profile.

`hmi/scripts/check_integration_profile.py` checks the resolved Kconfig and per-source definitions in the compilation database. Both `live` and `integration` must leave at least 160 KiB of internal DRAM at link time. Runtime heap usage, the size of a particular installation's inventory and hardware behavior still need separate measurements.

## Baseline and fallback

If a revision lacks `hmi/firmware/CMakeLists.txt` or `dependencies.lock`, the job **skips the build and says so in the summary and a warning annotation**. That outcome is not evidence of a green firmware build. The SVG check in `ci-hmi.yml` is not a firmware build either.

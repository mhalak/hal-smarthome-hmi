# HMI firmware CI

Workflow: `.github/workflows/ci-hmi-firmware.yml`. Build-only: no flash, merge or deploy automation. It is separate from `ci-hmi.yml`, which keeps validating the SVG/reference assets.

- **Toolchain:** the `espressif/idf` image pinned by digest to ESP-IDF v5.5.6, run with `docker run` after freeing runner disk space (the first run with a job container failed with "No space left on device"). Bump the digest deliberately in a PR.
- **Dependencies:** managed components resolve from the tracked `hmi/firmware/dependencies.lock` (LVGL 9.3.0). The job fails if the build changes the lock.
- **Triggers:** changes under `hmi/firmware/**` or the workflow file, on pull requests and `main`, plus manual dispatch. HMI unit/integration test changes also build on push to `main` so a test-only milestone merge produces exact-SHA firmware artifacts.
- **Builds:** pull requests and pushes build bench, `hwtest` and live. Production is built only on a manual workflow run, because live is the closest variant to production (owner decision 2026-12-08).
- **Variants:** production, bench, `hwtest` and live share one flash layout, `hmi/firmware/partitions.csv`: NVS and PHY at the ESP-IDF default offsets and a single 4 MiB factory app, no OTA (owner decision 2026-12-07: USB flashing is accepted in exchange for room for the V3 graphics). The 8 MiB flash setting is unchanged. CI checks the selected partition policy and ESP-IDF rejects images that do not fit. Use the partition table and flash arguments from the matching artifact, not a mixed variant.
- **Output:** step summary with commit, ESP-IDF version and SHA-256 and size of the app, bootloader and partition table; `.bin` files and `flash_args` are uploaded as a 14-day artifact for review.
- **Matches the bench build:** a local reference build uses the same ESP-IDF version and lock. A CI digest is not expected to equal the bench digest, because ESP-IDF embeds build time and paths.

## Baseline and fallback

If a revision lacks `hmi/firmware/CMakeLists.txt` or `dependencies.lock`, the job **skips the build and says so in the summary and a warning annotation**. That outcome is not evidence of a green firmware build. The SVG check in `ci-hmi.yml` is not a firmware build either.

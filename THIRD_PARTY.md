# Third-party components

This project does not vendor an SDK. Firmware dependencies are resolved by ESP-IDF's component manager and pinned in
`hmi/firmware/dependencies.lock`; the licence column is an expectation to be confirmed against each component's registry
page before a release, it is not a legal statement.

| Component | Locked version | Licence (to confirm) |
|---|---|---|
| `espressif/button` | 4.2.3 | Apache-2.0 expected (to check) |
| `espressif/cmake_utilities` | 0.5.3 | Apache-2.0 expected (to check) |
| `espressif/esp_lcd_touch` | 1.2.1 | Apache-2.0 expected (to check) |
| `espressif/esp_lcd_touch_gt911` | 1.2.2 | Apache-2.0 expected (to check) |
| `espressif/esp_lv_decoder` | 0.5.1 | Apache-2.0 expected (to check) |
| `espressif/esp_lv_fs` | 1.0.1 | Apache-2.0 expected (to check) |
| `espressif/esp_lvgl_adapter` | 0.5.2 | Apache-2.0 expected (to check) |
| `espressif/esp_mmap_assets` | 2.0.1 | Apache-2.0 expected (to check) |
| `espressif/esp_new_jpeg` | 1.0.2 | Apache-2.0 expected (to check) |
| `espressif/freetype` | 2.15.0 | FreeType License or GPL-2.0 (to check) |
| `espressif/knob` | 1.1.0 | Apache-2.0 expected (to check) |
| `espressif/libpng` | 1.6.59~1 | libpng license |
| `espressif/qoi` | 0.20260529.0 | Apache-2.0 expected (to check) |
| `espressif/zlib` | 1.4.0 | zlib license |
| `idf` | 5.5.6 | Apache-2.0 |
| `lvgl/lvgl` | 9.3.0 | MIT |

## Included source with its own licence

- `hmi/firmware/components/bsp/display_touch/`: display and touch bring-up derived from Waveshare board support code. Its
  `LICENSE` (Apache-2.0) stays with it and must be kept in any copy; some files carry an SPDX header from the original
  authors, which must be preserved.

## Home Assistant card

The Climate Lab card in `ha/` has no runtime dependencies beyond what Home Assistant already ships; it is built by
`tools/build_ha.py` without a package manager.

The project's own code is licensed under Apache-2.0; see the root LICENSE. Third-party components retain their own licences.

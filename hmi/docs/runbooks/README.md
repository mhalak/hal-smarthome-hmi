# HMI hardware bring-up

Target: Waveshare ESP32-S3-Touch-LCD-7 Rev. 1.2, 800 × 480 landscape. Use the `ESP32-S3-Touch-LCD-7` reference project for this test.

## Equipment and software

- Connect the board directly to the Windows PC with one USB-C data cable in the port marked `USB`. In PowerShell, compare the output of `[System.IO.Ports.SerialPort]::GetPortNames()` before and after connecting. This board exposed a native USB Serial/JTAG port in download mode and reported 16 MB flash and 8 MB PSRAM. The demo currently uses the vendor example's 8 MB flash layout.
- If a new port does not appear, hold `BOOT` while connecting USB and release it after connecting. Check Device Manager for the new port. The board also has a `UART1` USB-C connector through a CH343 bridge. For that route, check the board's UART selector and the Windows driver if the bridge appears as an unknown device. [Waveshare USB and UART FAQ](https://docs.waveshare.com/ESP32-S3-Touch-LCD-7/FAQ)
- Use [ESP-IDF v5.5.6](https://github.com/espressif/esp-idf/releases/tag/v5.5.6) as the initial toolchain candidate and LVGL 9 from the Waveshare example. The example uses `esp_lvgl_adapter` 0.5.x, which requires ESP-IDF 5.5 or later. [Adapter compatibility](https://components.espressif.com/components/espressif/esp_lvgl_adapter/versions/0.5.2/readme)

## First build and hardware checks

1. In an activated ESP-IDF PowerShell, open `examples/ESP-IDF/09_lvgl_v9_demo` from the [Waveshare samples](https://github.com/waveshareteam/ESP32-S3-Touch-LCD-7/tree/067da21f8a7f0db5855fb433a385e29b7de16edd/examples/ESP-IDF/09_lvgl_v9_demo). GT911 touch is enabled in this revision.
2. Select `esp32s3` with `idf.py set-target esp32s3` and run `idf.py build`. Record the vendor commit and the resolved dependency versions from `dependencies.lock` once the build succeeds.
3. Identify the board's actual COM port before writing firmware. Preserve any existing application or device data needed for recovery. In the example directory, run `idf.py -p <COM-port> flash monitor` with the confirmed port and use `Ctrl+]` to leave the serial monitor.
4. Verify a stable full-screen picture in landscape, touch alignment near all four corners and the center, backlight startup, and successful restart. Evaluate backlight switching and adjustable brightness separately on Rev. 1.2 before using them for AUTO mode.

## SmartHome demo

The [firmware project](../../firmware/) contains a small, read-only energy view based on [Energy Overview V3 without battery](../design/energy_overview_v3.md), and a second view with a touch counter. Both arrows should switch views. The exchange shown in the chart is positive for import and negative for export. The demo uses static data and backlight startup; AUTO rotation and MANUAL timeout are covered in the [common GUI requirements](../requirements/gui_requirements.md) for subsequent implementation.

The RGB LCD and GT911 port in `firmware/main/board` comes from [Waveshare revision 067da21](https://github.com/waveshareteam/ESP32-S3-Touch-LCD-7/tree/067da21f8a7f0db5855fb433a385e29b7de16edd/examples/ESP-IDF/09_lvgl_v9_demo/components). From the repository root in an activated ESP-IDF shell:

```powershell
idf.py -C hmi/firmware build
```

Once the build succeeds and the native USB COM port is confirmed, preserve the current flash contents for recovery. With the board in download mode, write the generated images using the verified port. After restart, check that the energy view appears, both arrows switch screens, and the counter increases by one per tap:

```powershell
Set-Location hmi/firmware/build
python -m esptool --chip esp32s3 --port <COM-port> --before no_reset --after hard_reset --baud 460800 write_flash '@flash_args'
```

On the initial Rev. 1.2 unit, esptool verified the application, bootloader and partition table writes over native USB. The board stayed in download mode after a software reset. Disconnecting its single USB power/data cable for five seconds and reconnecting it with BOOT released started the demo. The energy view and graph were confirmed on the physical LCD.

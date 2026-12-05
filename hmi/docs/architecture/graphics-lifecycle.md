# Graphics startup ownership — #74

System Manager calls graphics_start with a GUI-create callback. Graphics owns
panel/touch and ESP LV Adapter initialization, adapter task startup, locking
around GUI creation, unlock even on creation failure, and backlight enable
only on success. Board timing, rotation, tear mode, PSRAM and stack settings
are unchanged. A portable startup state machine reports typed errors and
latches partial failure rather than retrying unsafe hardware initialization.
The root preserves the prior fatal startup policy. The vendor BSP still uses
ESP_ERROR_CHECK internally; typed graphics errors cannot intercept those
fatal paths. Runtime stop/restart, raw display flush and touch polling are
deferred: LVGL remains the sole display/input owner.

BSP exposes the existing occupied GPIO list through hmi_board_reserved_gpios.
The root passes it to communication startup without embedding board pin
numbers or accessing ESP LV Adapter. This does not claim that any RS485
pins have been commissioned. The combined Waveshare driver retains its
vendor-dependent API inside the graphics/BSP boundary.

Portable host tests exercise startup order, every reported failure, unlock
on GUI failure and no repeated initialization. Both firmware builds and
physical LCD/touch/navigation/recovery acceptance remain required.

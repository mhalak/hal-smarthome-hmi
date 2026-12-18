#pragma once
#include <stddef.h>
#include <stdint.h>

/* Native USB Serial/JTAG RX only. NULL/0 initializes and drains pending input. */
int hmi_usb_import_read(uint8_t *out,size_t capacity);

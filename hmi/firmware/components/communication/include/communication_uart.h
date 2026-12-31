#ifndef SMARTHOME_COMMUNICATION_UART_H
#define SMARTHOME_COMMUNICATION_UART_H

/* UART ownership and pin policy for the RS485 driver, kept portable so it can be tested
 * against a fake driver. The ESP-IDF glue supplies the real operations. */
#include "communication_settings.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int port;                 /* UART controller */
    int tx, rx, de;           /* GPIOs, -1 = unassigned */
    uint32_t baud;            /* 0 = unassigned */
    comm_parity_t parity;
} comm_uart_params_t;

typedef struct {
    void *ctx;
    bool (*is_installed)(void *ctx, int port);                 /* port already has a driver (not ours) */
    bool (*install)(void *ctx, int port);                      /* false = install failed, nothing was created */
    bool (*configure)(void *ctx, const comm_uart_params_t *p); /* parameters, pins, RS485 mode, RX timeout */
    void (*remove)(void *ctx, int port);                       /* delete a driver THIS service installed */
} comm_uart_ops_t;

/* A GPIO that must never be used: not a GPIO of the ESP32-S3, strapping, USB, flash/PSRAM or
 * the default console pins, or listed in board_reserved (display, touch, I2C, ...). */
bool comm_gpio_reserved(int gpio, const int *board_reserved, size_t board_count);
/* Pure preflight shared by the selector and the driver. */
comm_error_t comm_uart_validate_pins(const comm_uart_params_t *params,
    const int *board_reserved,size_t board_count,int console_port);

/* Validates everything before the first driver call, then installs and configures.
 *   COMM_ERR_UNASSIGNED_RTU  a pin, the baud rate or the parity is not assigned
 *   COMM_ERR_SETTING         bad port, the console port, duplicated or reserved pins
 *   COMM_ERR_DRIVER          the port already has a driver (left untouched), our install
 *                            failed (nothing to delete), or setup failed (our driver removed)
 * console_port < 0 means there is no UART console. */
comm_error_t comm_uart_open(const comm_uart_ops_t *ops, const comm_uart_params_t *params,
                            const int *board_reserved, size_t board_count, int console_port);

#ifdef __cplusplus
}
#endif
#endif

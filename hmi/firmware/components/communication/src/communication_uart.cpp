#include "communication_uart.h"

extern "C" {

bool comm_gpio_reserved(int gpio, const int *board_reserved, size_t board_count)
{
    /* ESP32-S3 has GPIO0-21 and GPIO26-48. */
    if (gpio < 0 || gpio > 48 || (gpio >= 22 && gpio <= 25)) return true;
    if (gpio == 0 || gpio == 3 || gpio == 45 || gpio == 46) return true;   /* strapping */
    if (gpio == 19 || gpio == 20) return true;                              /* USB D-/D+ */
    if (gpio >= 26 && gpio <= 37) return true;                              /* SPI flash and PSRAM */
    if (gpio == 43 || gpio == 44) return true;                              /* default UART0 console */
    for (size_t i = 0; board_reserved && i < board_count; i++)
        if (board_reserved[i] == gpio) return true;
    return false;
}

comm_error_t comm_uart_validate_pins(const comm_uart_params_t *p,
                                    const int *board_reserved, size_t board_count, int console_port)
{
    if (!p || p->tx < 0 || p->rx < 0 || p->de < 0)
        return COMM_ERR_UNASSIGNED_RTU;
    if (p->port < 0 || p->port > 2 || p->port == console_port) return COMM_ERR_SETTING;
    if (p->tx == p->rx || p->tx == p->de || p->rx == p->de) return COMM_ERR_SETTING;
    if (comm_gpio_reserved(p->tx, board_reserved, board_count) ||
        comm_gpio_reserved(p->rx, board_reserved, board_count) ||
        comm_gpio_reserved(p->de, board_reserved, board_count))
        return COMM_ERR_SETTING;

    return COMM_OK;
}

comm_error_t comm_uart_open(const comm_uart_ops_t *ops, const comm_uart_params_t *p,
                            const int *board_reserved, size_t board_count, int console_port)
{
    if (!ops || !p || !ops->is_installed || !ops->install || !ops->configure || !ops->remove)
        return COMM_ERR_DRIVER;
    if (p->baud == 0 || p->parity == COMM_PARITY_UNSET) return COMM_ERR_UNASSIGNED_RTU;
    const auto pins=comm_uart_validate_pins(p,board_reserved,board_count,console_port);
    if (pins!=COMM_OK) return pins;
    /* Ownership: never install over, reconfigure or delete a driver that is not ours. */
    if (ops->is_installed(ops->ctx, p->port)) return COMM_ERR_DRIVER;
    if (!ops->install(ops->ctx, p->port)) return COMM_ERR_DRIVER;
    if (!ops->configure(ops->ctx, p)) {
        ops->remove(ops->ctx, p->port);        /* ours: installed a moment ago */
        return COMM_ERR_DRIVER;
    }
    return COMM_OK;
}

}

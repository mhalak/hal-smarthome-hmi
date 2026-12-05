#ifndef HMI_BOARD_PINS_H
#define HMI_BOARD_PINS_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Immutable complete set of currently occupied board display/touch pins.
 * Board revision and future pin reservations belong to BSP, not transport. */
const int *hmi_board_reserved_gpios(size_t *count);
#ifdef __cplusplus
}
#endif
#endif

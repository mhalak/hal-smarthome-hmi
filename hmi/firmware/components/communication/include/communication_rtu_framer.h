#ifndef SMARTHOME_COMMUNICATION_RTU_FRAMER_H
#define SMARTHOME_COMMUNICATION_RTU_FRAMER_H

/* Modbus RTU frame accumulation for the UART driver. Pure and portable.
 *
 * The frame boundary is NOT measured here and not by a task: it is the UART
 * peripheral's own receive-timeout event (line idle for COMM_RTU_RX_TIMEOUT_SYMBOLS),
 * which the driver reports by calling comm_rtu_framer_boundary(). A late task therefore
 * cannot merge two frames that the hardware saw as separate. Line errors (parity,
 * framing, break, FIFO or ring-buffer overflow) poison the frame in progress; everything
 * up to the next boundary is dropped, so the receiver resynchronises on silence. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { COMM_RTU_MAX_ADU = 256 };

/* RX timeout programmed into the UART, in UART symbol periods. A compliant master never
 * pauses more than 1.5 characters inside a frame and always leaves at least 3.5 between
 * frames, so any value in that range separates frames correctly. 3 is the value the
 * esp-modbus stack uses for the same purpose. Whether one "symbol period" is one bit or
 * one character on this chip is NOT verified here; the bench check must confirm that the
 * resulting silence lies between 1.5 and 3.5 characters at the installed baud rate. */
enum { COMM_RTU_RX_TIMEOUT_SYMBOLS = 3 };

typedef struct {
    uint8_t buf[COMM_RTU_MAX_ADU];
    uint16_t length;
    bool bad;               /* the pending frame is not trustworthy */
    uint32_t overflows;     /* frames dropped for exceeding the ADU limit */
    uint32_t dropped;       /* all frames dropped (overflow or line error) */
} comm_rtu_framer_t;

void comm_rtu_framer_init(comm_rtu_framer_t *f);
/* Appends received bytes to the pending frame. A null chunk or zero length is ignored. */
void comm_rtu_framer_push(comm_rtu_framer_t *f, const uint8_t *data, size_t length);
/* A line error was reported: the frame in progress, and the rest of it, is dropped. */
void comm_rtu_framer_mark_bad(comm_rtu_framer_t *f);
/* The UART reported that the line went idle: returns the pending frame (valid until the
 * next push) and starts a new one. False if nothing good is pending. */
bool comm_rtu_framer_boundary(comm_rtu_framer_t *f, const uint8_t **frame, size_t *length);
uint32_t comm_rtu_framer_overflows(const comm_rtu_framer_t *f);
uint32_t comm_rtu_framer_dropped(const comm_rtu_framer_t *f);

#ifdef __cplusplus
}
#endif
#endif

/*
 * Amusant v2 (Jellii Unleashed): external IR receiver on the Grove yellow pin (owner's Seeed cable), GPIO10 (CONFIG_AMUSANT_IR_EXT_RX, task 23;
 * requirements 4.14 and 4.15, design.md sections 8.11 and 10).
 *
 * This is the pin ownership layer of the gate. It owns GPIO10 only and has no reference to any other pin. GPIO10 is
 * never an output: the port below has no function that could make it one (no direction, no level, no output signal).
 * The pin is touched only between amusant_ir_ext_rx_open() and amusant_ir_ext_rx_close(), that is during one learn from
 * the external receiver. At boot, during a send, during a learn with the built-in receiver and while idle nothing here
 * runs, so the pin keeps the chip default (an unconfigured input).
 *
 * Plain C, no ESP-IDF dependency: the ESP binding (amusant_ir_esp.c) implements the port with the RMT and GPIO drivers,
 * the host test (tests/v2/amusant_ir_ext_rx_test.c) with a fake port that records the pin number of every call and fails
 * on a call for any other pin.
 */
#pragma once

#include <stdbool.h>

#include "amusant_grove_pins.h"
#include "amusant_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AMUSANT_IR_EXT_RX_GPIO AMUSANT_GROVE_G10_GPIO

typedef struct {
    /* Creates and enables an RMT receive channel whose input is `gpio`. The driver makes the pin an input (no output
     * direction, no pull change). AMUSANT_OK or a failure; after a failure the caller still runs channel_close and
     * pin_release, so a half-built channel must be safe to close. */
    amusant_status_t (*channel_open)(void *ctx, int gpio);
    /* Disables and deletes the channel opened on `gpio` (a no-op when there is none). */
    void (*channel_close)(void *ctx, int gpio);
    /* Gives `gpio` back as an unconfigured input: GPIO function, input and output disabled, no pull, interrupt off. */
    void (*pin_release)(void *ctx, int gpio);
    void *ctx;
} amusant_ir_ext_rx_port_t;

typedef struct {
    bool open;
} amusant_ir_ext_rx_t;

/* Opens the receive channel on GPIO10. AMUSANT_BUSY if already open. On any failure the channel is closed and the pin
 * released before the call returns, so nothing is left behind and the caller keeps no HAVE_RX. */
amusant_status_t amusant_ir_ext_rx_open(amusant_ir_ext_rx_t *x, const amusant_ir_ext_rx_port_t *port);

/* Deletes the channel, then releases the pin. A no-op when not open (so every exit path may call it, once or twice). */
void amusant_ir_ext_rx_close(amusant_ir_ext_rx_t *x, const amusant_ir_ext_rx_port_t *port);

bool amusant_ir_ext_rx_is_open(const amusant_ir_ext_rx_t *x);

#ifdef __cplusplus
}
#endif

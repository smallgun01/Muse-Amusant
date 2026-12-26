/*
 * Amusant v2: GPIO10 ownership for the external IR receiver (host-testable, no ESP-IDF).
 * Compiled only with CONFIG_AMUSANT_IR_EXT_RX (components/amusant/CMakeLists.txt).
 */
#include "amusant_ir_ext_rx.h"

amusant_status_t amusant_ir_ext_rx_open(amusant_ir_ext_rx_t *x, const amusant_ir_ext_rx_port_t *port)
{
    if (!x || !port || !port->channel_open || !port->channel_close || !port->pin_release) {
        return AMUSANT_INVALID;
    }
    if (x->open) {
        return AMUSANT_BUSY;
    }
    amusant_status_t st = port->channel_open(port->ctx, AMUSANT_IR_EXT_RX_GPIO);
    if (st != AMUSANT_OK) {
        /* a failed open leaves the pin as it found it: the driver may have switched the input on before it failed */
        port->channel_close(port->ctx, AMUSANT_IR_EXT_RX_GPIO);
        port->pin_release(port->ctx, AMUSANT_IR_EXT_RX_GPIO);
        return st;
    }
    x->open = true;
    return AMUSANT_OK;
}

void amusant_ir_ext_rx_close(amusant_ir_ext_rx_t *x, const amusant_ir_ext_rx_port_t *port)
{
    if (!x || !port || !x->open) {
        return;
    }
    x->open = false;
    port->channel_close(port->ctx, AMUSANT_IR_EXT_RX_GPIO); /* the channel first: it holds the pin's input route */
    port->pin_release(port->ctx, AMUSANT_IR_EXT_RX_GPIO);
}

bool amusant_ir_ext_rx_is_open(const amusant_ir_ext_rx_t *x)
{
    return x && x->open;
}

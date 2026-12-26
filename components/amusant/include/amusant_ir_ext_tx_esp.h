/*
 * Amusant v2 (Jellii Unleashed): the ESP-IDF pin operations of the external emitter gate (CONFIG_AMUSANT_IR_EXT_TX), the three
 * that amusant_ir_ext_tx_port_t needs. They are the only GPIO output calls of the gate and live in amusant_ir_ext_tx_esp.c, so
 * that amusant_ir_esp.c makes none. The pin is always the one the host-testable layer passes (GPIO9, amusant_grove_pins.h).
 */
#pragma once

#include "amusant_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* gpio: plain GPIO output, level low, no peripheral signal, no pull (level first, then the route, then the direction). */
amusant_status_t amusant_ir_ext_tx_esp_pin_low(void *ctx, int gpio);
/* The peripheral signal index that drives the built-in LED pad (GPIO46) right now: gpio_get_io_config sig_out. Read only. */
amusant_status_t amusant_ir_ext_tx_esp_tx_signal(void *ctx, int *sig);
/* Routes `gpio` to the peripheral output signal `sig` (esp_rom_gpio_connect_out_signal, not inverted). */
amusant_status_t amusant_ir_ext_tx_esp_pin_connect(void *ctx, int gpio, int sig);

#ifdef __cplusplus
}
#endif

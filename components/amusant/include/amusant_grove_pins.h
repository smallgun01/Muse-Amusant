/*
 * Amusant v2 (Jellii Unleashed): the two Grove signal pins of the StickS3 and their owners (design.md 8.11).
 *
 * G9 (white on owner's Seeed cable) belongs to the external emitter gate CONFIG_AMUSANT_IR_EXT_TX (task 21, separate PR)
 * and G10 (yellow on owner's Seeed cable) to the external receiver gate CONFIG_AMUSANT_IR_EXT_RX (task 23). Always trace
 * by StickS3 PORT.A pinout (GND, 5V, G9, G10) and PCB silkscreen, not wire color alone. Both are fixed constants: no
 * Kconfig pin choice, no runtime selection. A gate's code uses only its own constant; this header exists so that the two
 * pins are written once and a build-time assertion proves that they differ. Pin numbers: M5Stack StickS3 page, "PinMap",
 * PORT.A (GND, 5V, G9, G10), read 2026-12-23 (docs/v2/ir-ext-rx.md).
 *
 * Plain C, no ESP-IDF dependency.
 */
#pragma once

#define AMUSANT_GROVE_G9_GPIO 9   /* white on owner's Seeed cable: external emitter output (task 21, separate PR) */
#define AMUSANT_GROVE_G10_GPIO 10 /* yellow on owner's Seeed cable: external receiver input (task 23) */

/* Fails the compile when two pin constants are equal. The build uses it on the two constants above; a host test uses it
 * with equal values to prove that it fails. */
#define AMUSANT_GROVE_PINS_DISTINCT(a, b) _Static_assert((a) != (b), "the Grove pins G9 and G10 must differ")

AMUSANT_GROVE_PINS_DISTINCT(AMUSANT_GROVE_G9_GPIO, AMUSANT_GROVE_G10_GPIO);

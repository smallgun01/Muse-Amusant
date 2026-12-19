/*
 * Amusant v2 (Jellii Unleashed): curated IR transmit presets (CONFIG_AMUSANT_IR_PRESETS). Plain C, no ESP-IDF
 * dependency: host tests build it (tests/v2/amusant_presets_test.c).
 *
 * A fixed, compile-time table of a few NEC signals for checking the transmit path on a bench (docs/v2/ir-tx-presets.md).
 * Nothing here is input by a remote party, swept or guessed: the owner picks one entry on the device, confirms it, and
 * it becomes an ordinary store record (Muse permission off). The table has no raw timings; a frame is built by the NEC
 * codec like any learned one.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "amusant_nec.h"
#ifdef __cplusplus
extern "C" {
#endif
#define AMUSANT_PRESET_MAX 8u /* table size bound */
typedef struct {
    const char *id;     /* stable ASCII name, unique in the table (not stored) */
    const char *label;  /* record label: ASCII, 1..AMUSANT_STORE_LABEL_MAX; short enough for the menu line */
    uint8_t variant;    /* amusant_nec_variant_t */
    uint16_t address;
    uint8_t command;
    const char *source; /* where the code comes from (paraphrased; see docs/v2/ir-tx-presets.md) */
} amusant_preset_t;
size_t amusant_preset_count(void);
/* NULL when idx is out of range. */
const amusant_preset_t *amusant_preset_get(size_t idx);
/* The preset's frame; false (and *out untouched) for an unknown index or a frame the codec rejects. */
bool amusant_preset_frame(size_t idx, amusant_nec_frame_t *out);
#ifdef __cplusplus
}
#endif

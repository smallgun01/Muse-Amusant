/*
 * Amusant v2 (Jellii Unleashed): curated IR transmit presets (CONFIG_AMUSANT_IR_PRESETS). Plain C, no ESP-IDF
 * dependency: host tests build it (tests/v2/amusant_presets_test.c).
 *
 * A fixed, compile-time table of a few built-in signals (docs/v2/ir-tx-presets.md): NEC frames, and built-in fixed long
 * frames (a protocol id plus a payload generated offline, compiled in: amusant_ir_long.h). Nothing here is input by a
 * remote party, swept or guessed: the owner picks one entry on the device, confirms it, and it becomes an ordinary store
 * record (Muse permission off). A NEC entry becomes an NEC record; a long-frame entry becomes a small reference record
 * (protocol + frame id), never its bytes. The table has no raw timings and no waveform.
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
    uint8_t variant;    /* amusant_nec_variant_t; ignored for a long-frame entry */
    uint16_t address;
    uint8_t command;
    uint8_t long_proto; /* 0: a NEC entry. Else AMUSANT_LONG_PROTO_*: a built-in long frame (amusant_ir_long.h) */
    uint8_t long_id;    /* the long frame's id within that protocol */
    const char *source; /* where the code comes from (paraphrased; see docs/v2/ir-tx-presets.md) */
} amusant_preset_t;
size_t amusant_preset_count(void);
/* NULL when idx is out of range. */
const amusant_preset_t *amusant_preset_get(size_t idx);
/* The preset's frame (a NEC frame, or the small reference of a long frame); false (and *out untouched) for an unknown
 * index, a frame the codec rejects, or a reference to a long frame this image does not have. */
bool amusant_preset_frame(size_t idx, amusant_nec_frame_t *out);
#ifdef __cplusplus
}
#endif

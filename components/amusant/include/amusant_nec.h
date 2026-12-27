/*
 * Amusant v2 (Jellii Unleashed): NEC infrared codec (G1, CONFIG_AMUSANT_IR).
 *
 * Pure C, no ESP-IDF dependency: host tests build it
 * (tests/v2/amusant_ir_test.c). The ESP binding (amusant_ir_esp.c) moves
 * packed words between this code and the RMT driver.
 *
 * Scope (docs/v2/ir-service.md section 5): NEC only, standard (8-bit address
 * + inverse) and extended (16-bit address) frames, command always checked
 * against its inverse. Repeat-only captures, malformed timings, wrong
 * lengths and non-NEC 32-bit protocols are rejected. Nothing here sweeps or
 * guesses addresses; a frame only exists after a successful decode or from
 * a validated record.
 *
 * Packed words use the layout of ESP-IDF's rmt_symbol_word_t
 * (hal/rmt_types.h): duration0 bits 0-14, level0 bit 15, duration1 bits
 * 16-30, level1 bit 31; the ESP binding checks this with a static assert.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Nominal NEC timings (microseconds), as in the M5Stack StickS3 IR example. */
#define AMUSANT_NEC_LEADER_MARK_US 9000u
#define AMUSANT_NEC_LEADER_SPACE_US 4500u
#define AMUSANT_NEC_REPEAT_SPACE_US 2250u
#define AMUSANT_NEC_BIT_MARK_US 560u
#define AMUSANT_NEC_ZERO_SPACE_US 560u
#define AMUSANT_NEC_ONE_SPACE_US 1690u
#define AMUSANT_NEC_PERIOD_US 108000u /* frame start to the next repeat start */

/* Accepted decode windows (inclusive, microseconds). Real receivers stretch
 * or shrink marks by up to about 100 us (vendor capture: 536-591 us marks);
 * the windows do not overlap, so every pulse classifies one way only. */
#define AMUSANT_NEC_LEADER_MARK_MIN 6500u
#define AMUSANT_NEC_LEADER_MARK_MAX 11500u
#define AMUSANT_NEC_LEADER_SPACE_MIN 3300u
#define AMUSANT_NEC_LEADER_SPACE_MAX 5700u
#define AMUSANT_NEC_REPEAT_SPACE_MIN 1650u
#define AMUSANT_NEC_REPEAT_SPACE_MAX 2900u
#define AMUSANT_NEC_BIT_MARK_MIN 300u
#define AMUSANT_NEC_BIT_MARK_MAX 900u
#define AMUSANT_NEC_ZERO_SPACE_MIN 300u
#define AMUSANT_NEC_ZERO_SPACE_MAX 900u
#define AMUSANT_NEC_ONE_SPACE_MIN 1200u
#define AMUSANT_NEC_ONE_SPACE_MAX 2200u

/* A data frame is leader + 32 bits + stop mark; a repeat is leader + stop. */
#define AMUSANT_NEC_FRAME_PAIRS 34u
#define AMUSANT_NEC_REPEAT_PAIRS 2u

/* Bounds. One capture holds at most AMUSANT_IR_RX_MAX_WORDS symbols (longer
 * bursts are truncated by the driver and rejected by length). A transmission
 * is the frame plus at most AMUSANT_NEC_MAX_REPEATS repeat codes and must
 * fit one 48-symbol RMT block with room for the driver's end marker, so no
 * refill interrupt runs mid-transmission (docs/v2/ir-service.md 5.3). */
#define AMUSANT_IR_RX_MAX_WORDS 64u
#define AMUSANT_NEC_MAX_REPEATS 3u
#define AMUSANT_IR_TX_MAX_WORDS 47u
#define AMUSANT_RMT_DURATION_MAX 32767u

typedef enum {
    AMUSANT_NEC_STANDARD = 1, /* address byte + its inverse; address <= 0xFF */
    AMUSANT_NEC_EXTENDED = 2, /* 16-bit address whose high byte is not the inverse of the low byte */
    AMUSANT_FRAME_LONG_REF = 3, /* not a NEC frame: a reference to a built-in fixed long frame (see below) */
#if CONFIG_AMUSANT_IR_LEARN_LONG
    AMUSANT_FRAME_LONG_LEARNED = 4, /* task 24: reference to a device-learned long-frame slot (1..4) in store schema 2 */
#endif
} amusant_nec_variant_t;

typedef struct {
    uint16_t address;
    uint8_t command;
    uint8_t variant; /* amusant_nec_variant_t */
} amusant_nec_frame_t;

/*
 * Built-in fixed long frames (docs/v2/ir-tx-presets.md): a record may hold only a small reference to a frame whose bytes
 * are compiled into the image (amusant_ir_long.h). The reference rides in the same frame struct: variant
 * AMUSANT_FRAME_LONG_REF, address = (protocol << 8) | frame id, command 0. It carries no waveform and no payload bytes;
 * it is sendable only where the image has such frames (a port without tx_send_long answers UNSUPPORTED).
 */
#define AMUSANT_LONG_PROTO_HITACHI_AC344 1u
#define AMUSANT_LONG_ID_MAX 8u /* ids 1..8 */
/* One mark (carrier on) and the following space (carrier off). A space of 0
 * ends the signal (the receiver went idle). */
typedef struct {
    uint16_t mark_us;
    uint16_t space_us;
} amusant_ir_pulse_t;

typedef enum {
    AMUSANT_NEC_OK = 0,
    AMUSANT_NEC_REPEAT_ONLY, /* a valid repeat code: not a new command, never learned */
    AMUSANT_NEC_EMPTY,       /* no pulses */
    AMUSANT_NEC_BAD_LENGTH,  /* neither 34 nor 2 pairs: noise, truncated or another protocol */
    AMUSANT_NEC_BAD_LEADER,
    AMUSANT_NEC_BAD_BIT,     /* a data mark or space outside its window */
    AMUSANT_NEC_BAD_STOP,
    AMUSANT_NEC_BAD_CHECK,   /* command byte is not followed by its inverse: not NEC */
    AMUSANT_NEC_BAD_LEVEL,   /* a captured symbol has the wrong polarity */
    AMUSANT_NEC_BAD_ARG,     /* NULL, invalid frame or repeat count, buffer too small */
    AMUSANT_NEC_RESULT_COUNT_
} amusant_nec_result_t;

const char *amusant_nec_result_name(amusant_nec_result_t r);

/* A well-formed reference (protocol known, id in range, command 0). Whether the image has the frame is not checked here. */
bool amusant_frame_is_long_ref(const amusant_nec_frame_t *f);
amusant_nec_frame_t amusant_frame_make_long_ref(uint8_t protocol, uint8_t id);
#if CONFIG_AMUSANT_IR_LEARN_LONG
bool amusant_frame_is_long_learned(const amusant_nec_frame_t *f);
amusant_nec_frame_t amusant_frame_make_long_learned(uint8_t protocol, uint8_t slot_id, uint8_t len);
#endif
/* A frame the store and the broker may hold: a valid NEC frame or a well-formed long-frame reference. */
bool amusant_frame_holdable(const amusant_nec_frame_t *f);
/* True for a canonical frame: STANDARD with address <= 0xFF, or EXTENDED
 * whose high address byte is not the inverse of the low byte (that bit
 * pattern is a standard frame and decodes as one). */
bool amusant_nec_frame_valid(const amusant_nec_frame_t *f);

/* Decodes exactly one frame (34 pairs) or repeat (2 pairs). The final space
 * is not checked (it is the idle time after the stop mark). */
amusant_nec_result_t amusant_nec_decode(const amusant_ir_pulse_t *p, size_t n, amusant_nec_frame_t *out);

/* The 34 nominal pairs of a frame (final space 0). Returns 34, or 0 for an
 * invalid frame or cap < 34. */
size_t amusant_nec_encode_pulses(const amusant_nec_frame_t *f, amusant_ir_pulse_t *out, size_t cap);

/* Packs one RMT symbol word. Durations above AMUSANT_RMT_DURATION_MAX are clamped. */
uint32_t amusant_rmt_word(uint32_t d0, bool l0, uint32_t d1, bool l1);

/*
 * Builds the TX words for one frame plus `repeats` repeat codes, marks at
 * level 1 (the RMT carrier modulates the high level), spaces at level 0, the
 * NEC period kept between starts. Returns the word count, or -1 if the frame
 * is invalid, repeats > AMUSANT_NEC_MAX_REPEATS or cap is too small. The
 * count never exceeds AMUSANT_IR_TX_MAX_WORDS.
 */
int amusant_nec_build_tx(const amusant_nec_frame_t *f, unsigned repeats, uint32_t *words, size_t cap);

/*
 * Converts captured RMT words to pulses. mark_level is the level the
 * receiver output has during a mark (0 for the StickS3's active-low
 * receiver, vendor capture). Every word must be mark then space; a word
 * whose space duration is 0 ends the capture. Returns the pair count, or 0
 * with *err set (BAD_LEVEL, BAD_LENGTH if more than cap pairs, BAD_ARG).
 */
size_t amusant_ir_rx_to_pulses(const uint32_t *words, size_t n, bool mark_level, amusant_ir_pulse_t *out, size_t cap,
                               amusant_nec_result_t *err);

/* 16-bit FNV-1a tag of a frame, so the wired bench console can show "the
 * same button again" without printing the address and command (requirement
 * 10.1). It reduces casual exposure only: the input space is small, so the
 * tag is not a secret and serial captures stay private. */
uint16_t amusant_nec_fingerprint(const amusant_nec_frame_t *f);

#ifdef __cplusplus
}
#endif

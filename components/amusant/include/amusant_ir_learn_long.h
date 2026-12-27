/*
 * Amusant v2 (Jellii Unleashed): learned long-frame decoder & validator (task 24,
 * CONFIG_AMUSANT_IR_LEARN_LONG; requirements 4.16-4.19, design.md section 11).
 *
 * Plain C, no ESP-IDF dependency, no dynamic allocation, no GPIO references.
 * Captures come only from the device's own 38 kHz external receiver
 * (under CONFIG_AMUSANT_IR_EXT_RX). This file decodes and strictly validates
 * known pulse-distance long frames into bounded protocol-decoded bytes
 * (<= AMUSANT_LONG_LEARN_MAX_PAYLOAD bytes; never raw timing records).
 *
 * All public symbols use the prefix amusant_learnlong_ so the link report's
 * non-overlapping bucket matches them cleanly without colliding with
 * amusant_ir_ or amusant_long_.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "amusant_nec.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AMUSANT_LONG_LEARN_MAX_PAYLOAD 64u      /* requirement 4.17 */
#define AMUSANT_LONG_LEARN_MAX_RECORDS 4u       /* requirement 4.17 */
#define AMUSANT_LONG_LEARN_MAX_PAIRS 400u       /* requirement 4.16 */
#define AMUSANT_LONG_LEARN_MAX_DURATION_US 1000000u /* 1 s capture window (req 4.16) */
#define AMUSANT_LONG_LEARN_RX_WORDS 408u        /* transient RX buffer (>400 to catch overflow) */
#define AMUSANT_LONG_LEARN_CARRIER_HZ 38000u    /* external receiver demodulates ~38 kHz only */

typedef enum {
    AMUSANT_LEARNLONG_OK = 0,
    AMUSANT_LEARNLONG_EMPTY,
    AMUSANT_LEARNLONG_BAD_ARG,
    AMUSANT_LEARNLONG_BAD_LEVEL,
    AMUSANT_LEARNLONG_TOO_LONG,          /* total captured duration > 1 s */
    AMUSANT_LEARNLONG_TOO_MANY_PAIRS,    /* > 400 mark/space pairs */
    AMUSANT_LEARNLONG_REPEAT_ONLY,       /* NEC repeat code: never learned */
    AMUSANT_LEARNLONG_BAD_LENGTH,        /* pair count does not match any supported long protocol */
    AMUSANT_LEARNLONG_UNSUPPORTED_CARRIER, /* unknown protocol or carrier != 38 kHz */
    AMUSANT_LEARNLONG_BAD_HEADER,        /* header mark/space out of range */
    AMUSANT_LEARNLONG_BAD_TIMING,        /* bit mark, bit space, or stop mark out of range */
    AMUSANT_LEARNLONG_BAD_CHECK,         /* fixed header bytes or inverse-pair checksum failed */
    AMUSANT_LEARNLONG_RESULT_COUNT_
} amusant_learnlong_result_t;

typedef struct {
    uint8_t proto;          /* AMUSANT_LONG_PROTO_* */
    uint32_t carrier_hz;
    uint8_t payload_len;    /* decoded bytes (<= AMUSANT_LONG_LEARN_MAX_PAYLOAD) */
    uint16_t expected_pairs;/* 1 header + payload_len * 8 + 1 stop */
    uint16_t hdr_mark_min_us, hdr_mark_max_us;
    uint16_t hdr_space_min_us, hdr_space_max_us;
    uint16_t bit_mark_min_us, bit_mark_max_us;
    uint16_t zero_space_min_us, zero_space_max_us;
    uint16_t one_space_min_us, one_space_max_us;
    uint16_t stop_mark_min_us, stop_mark_max_us;
} amusant_learnlong_proto_t;

typedef struct {
    uint8_t proto; /* AMUSANT_LONG_PROTO_* */
    uint8_t len;   /* <= AMUSANT_LONG_LEARN_MAX_PAYLOAD */
    uint8_t bytes[AMUSANT_LONG_LEARN_MAX_PAYLOAD];
} amusant_learnlong_frame_t;

const char *amusant_learnlong_result_name(amusant_learnlong_result_t r);

/* Lookup supported learnable long-frame protocol descriptor (NULL if unknown). */
const amusant_learnlong_proto_t *amusant_learnlong_proto(uint8_t proto);

/* Validates protocol id, 38 kHz carrier, payload length, and protocol checksum / header rules. */
amusant_learnlong_result_t amusant_learnlong_validate_bytes(uint8_t proto, const uint8_t *bytes, size_t len);

/*
 * Decodes captured RMT symbol words (mark_level = 0 for active-low IRM-3638N3) into
 * validated decoded bytes. Enforces all requirement 4.16 bounds before accepting:
 * carrier 38 kHz, duration <= 1 s, pairs <= 400, non-overlapping mark/space windows,
 * exact protocol length, and inverse-pair checksum.
 * Note: trailing space of the stop mark (idle time) is not included in the duration check.
 */
amusant_learnlong_result_t amusant_learnlong_decode(const uint32_t *words, size_t n, bool mark_level,
                                                    amusant_learnlong_frame_t *out);

/*
 * Formats a validated learned record as "proto=<id> len=<n> bytes=<HEX>" for the
 * wired-only bench readback (requirement 4.19). Never called from Muse or BLE paths.
 * Returns written length (excluding NUL), or -1 if invalid or cap too small.
 */
int amusant_learnlong_format_hex(const amusant_learnlong_frame_t *rec, char *out, size_t cap);

#ifdef __cplusplus
}
#endif

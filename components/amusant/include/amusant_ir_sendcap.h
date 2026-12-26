/*
 * Amusant v2 (Jellii Unleashed): the send-and-capture comparator (task 21, requirement 4.13(b), design 8.10).
 * Compiled only where both CONFIG_AMUSANT_IR_EXT_TX and CONFIG_AMUSANT_IR_EXT_RX are on (BetaRail): the capture half is code
 * of the receiver gate, the send half code of the emitter gate. Plain C, no ESP-IDF dependency.
 *
 * It compares what the external receiver captured (RMT words of the demodulated envelope, one send) with the frame that was
 * sent, by the tolerances fixed in the spec: a NEC frame decodes to the sent address and command; an AC344 frame decodes to
 * the sent 43 bytes, LSB first; every mark and space is within the larger of 20 % and 150 us of its nominal value (NEC header
 * 9000/4500, bit mark 560, space 560 or 1690; AC344 header 3300/1700, bit mark 400, space 500 or 1250). The gap after an AC344
 * frame (about 100 ms) is not visible to the receiver channel (its 20 ms idle threshold ends the capture after the stop
 * mark), so it is not compared. The comparator reads only; it accepts nothing from a remote party.
 *
 * Order of the checks, so that "the first mismatch" is well defined: no capture, polarity, number of pairs, decoded data
 * (NEC address, NEC command, AC344 byte), then timing (header mark, header space, bit mark, bit space, stop mark).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "amusant_ir_long.h"
#include "amusant_nec.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The capture buffer of the bench step, in RMT symbols (one symbol = one mark and its space): the AC344 frame is 346 pairs
 * (header + 344 bits + stop mark), so 400 leaves room for a leading glitch or two. 1600 bytes of internal RAM, allocated for
 * the send-and-capture transaction only (the NEC learn keeps AMUSANT_IR_RX_MAX_WORDS). */
#define AMUSANT_IR_SENDCAP_RX_WORDS 400u
/* After the transmission is done and the rail is released, the wait for the capture to end (idle 20 ms after the last mark). */
#define AMUSANT_IR_SENDCAP_COLLECT_MS 300u

#define AMUSANT_SENDCAP_TOL_PCT 20u
#define AMUSANT_SENDCAP_TOL_MIN_US 150u
#define AMUSANT_SENDCAP_NEC_PAIRS 34u /* header + 32 bits + stop mark */
#define AMUSANT_SENDCAP_RAW_PAIRS 8u  /* captured pairs kept in the result for the wired line */

typedef enum {
    AMUSANT_SENDCAP_OK = 0,
    AMUSANT_SENDCAP_NO_CAPTURE, /* nothing was captured (receiver not wired, powered or in view) */
    AMUSANT_SENDCAP_BAD_LEVEL,  /* a symbol with the wrong polarity */
    AMUSANT_SENDCAP_LENGTH,     /* the number of pairs differs from the sent frame's */
    AMUSANT_SENDCAP_DECODE,     /* NEC only: the capture does not decode as one NEC frame */
    AMUSANT_SENDCAP_ADDRESS,    /* NEC address differs */
    AMUSANT_SENDCAP_COMMAND,    /* NEC command differs */
    AMUSANT_SENDCAP_BYTE,       /* AC344 byte differs (index = byte number) */
    AMUSANT_SENDCAP_TIMING,     /* a mark or space outside max(20 %, 150 us) of nominal */
    AMUSANT_SENDCAP_UNSUPPORTED /* the sent frame is not one the comparator knows */
} amusant_sendcap_mismatch_t;

typedef enum {
    AMUSANT_SENDCAP_E_HDR_MARK = 0,
    AMUSANT_SENDCAP_E_HDR_SPACE,
    AMUSANT_SENDCAP_E_BIT_MARK,
    AMUSANT_SENDCAP_E_BIT_SPACE,
    AMUSANT_SENDCAP_E_STOP_MARK,
} amusant_sendcap_elem_t;

typedef struct {
    bool pass;
    uint8_t proto;               /* 0 NEC, else the AMUSANT_LONG_PROTO_* id */
    amusant_sendcap_mismatch_t mismatch; /* the first mismatch (OK when pass) */
    uint16_t pairs, expect_pairs;        /* captured and expected mark/space pairs */
    uint16_t index;              /* AC344: byte number of a BYTE mismatch; TIMING: pair index of the first failure */
    uint8_t expect_byte, got_byte;       /* AC344 BYTE mismatch only (the built-in frames are public, compiled into the image) */
    amusant_sendcap_elem_t elem; /* TIMING: which element failed first */
    int32_t measured_us, nominal_us, tol_us; /* TIMING: the first failure */
    uint16_t timing_fails;       /* elements out of tolerance in the whole capture */
    int32_t worst_dev_us;        /* the largest |measured - nominal| over the compared elements (signed) */
    uint16_t worst_index;
    uint16_t hdr_mark_us, hdr_space_us;  /* measured header */
    uint16_t mark_min_us, mark_max_us;   /* data marks */
    uint16_t zero_min_us, zero_max_us;   /* spaces classified as 0 (0 = none) */
    uint16_t one_min_us, one_max_us;     /* spaces classified as 1 */
    uint16_t tag_sent, tag_cap;  /* NEC only: amusant_nec_fingerprint of the sent frame and of the decoded capture (0: none) */
    uint16_t symbols;            /* RMT symbols captured */
    uint16_t raw[AMUSANT_SENDCAP_RAW_PAIRS][2]; /* the first captured pairs: mark, space (0 beyond the capture) */
} amusant_sendcap_result_t;

/* tolerance of one element: max(20 % of nominal, 150 us) */
uint32_t amusant_sendcap_tol_us(uint32_t nominal_us);

/* Compares a capture (n RMT symbols, marks at mark_level) with the NEC frame that was sent (one frame, no repeats). */
void amusant_sendcap_compare_nec(const uint32_t *words, size_t n, bool mark_level, const amusant_nec_frame_t *sent,
                                 amusant_sendcap_result_t *out);
#if CONFIG_AMUSANT_IR_PRESETS
/* Same for a built-in long frame (needs amusant_ir_long.c). */
void amusant_sendcap_compare_long(const uint32_t *words, size_t n, bool mark_level, const amusant_long_frame_t *sent,
                                  amusant_sendcap_result_t *out);
#endif
/* Resolves a frame reference and compares: NEC for a NEC frame, the built-in table for a long-frame reference. */
void amusant_sendcap_compare(const uint32_t *words, size_t n, bool mark_level, const amusant_nec_frame_t *sent,
                             amusant_sendcap_result_t *out);

const char *amusant_sendcap_mismatch_name(amusant_sendcap_mismatch_t m);
const char *amusant_sendcap_elem_name(amusant_sendcap_elem_t e);

/* Bounded wired lines (no newline). The first: verdict, the first mismatch and the timing summary; never a NEC address or
 * command (the bench prints the 16-bit tags of the sent and the decoded frame, like the learn). The second: the first
 * AMUSANT_SENDCAP_RAW_PAIRS pairs of the capture. Both return the length stored (snprintf semantics). */
int amusant_sendcap_format(const amusant_sendcap_result_t *r, char *buf, unsigned cap);
int amusant_sendcap_format_raw(const amusant_sendcap_result_t *r, char *buf, unsigned cap);

#ifdef __cplusplus
}
#endif

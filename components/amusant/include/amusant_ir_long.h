/*
 * Amusant v2 (Jellii Unleashed): built-in fixed long IR frames (CONFIG_AMUSANT_IR_PRESETS, BetaRail only).
 * Plain C, no ESP-IDF dependency: host tests build it (tests/v2/amusant_long_test.c); the ESP binding
 * (amusant_ir_esp.c) supplies the RMT calls through amusant_long_tx_ops_t.
 *
 * A long frame is a protocol id plus a fixed byte payload compiled into the image, generated offline
 * (scripts/v2/ir/hitachi_ac344.py; docs/v2/ir-tx-presets.md). Nothing here accepts a waveform, bytes or a timing from
 * outside: a record names a frame only by a small reference (amusant_frame_make_long_ref), resolved against this table.
 * There is no sweep and no search over payloads.
 *
 * Pulse-distance shape (one per protocol, amusant_long_proto_t): header mark + space, then every payload bit LSB first
 * as bit mark + zero/one space, then a stop mark and a gap. The ESP side builds it as one composite RMT encoder
 * (header copy encoder, bytes encoder, stop copy encoder) so no symbol buffer is needed.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "amusant_nec.h"
#include "amusant_types.h"
#ifdef __cplusplus
extern "C" {
#endif
#define AMUSANT_LONG_PAYLOAD_MAX 48u
#define AMUSANT_LONG_STOP_WORDS_MAX 4u
typedef struct {
    uint8_t proto; /* AMUSANT_LONG_PROTO_* */
    uint16_t hdr_mark_us, hdr_space_us, bit_mark_us, zero_space_us, one_space_us, stop_mark_us;
    uint32_t gap_us;      /* carrier-off time after the stop mark */
    uint32_t carrier_hz;
    uint8_t duty_pct;
    uint8_t payload_len;
} amusant_long_proto_t;
typedef struct {
    uint8_t proto;
    uint8_t id; /* 1..AMUSANT_LONG_ID_MAX, stable: stored records name it */
    const uint8_t *bytes;
} amusant_long_frame_t;
const amusant_long_proto_t *amusant_long_proto(uint8_t proto);
/* ref = (protocol << 8) | id, as in amusant_frame_make_long_ref. NULL when this image has no such frame. */
const amusant_long_frame_t *amusant_long_find(uint16_t ref);
size_t amusant_long_count(void);
const amusant_long_frame_t *amusant_long_at(size_t idx);
/* RMT symbol words (amusant_rmt_word layout; marks at level 1, spaces at level 0). */
uint32_t amusant_long_header_word(const amusant_long_proto_t *p);
void amusant_long_bit_words(const amusant_long_proto_t *p, uint32_t *bit0, uint32_t *bit1);
/* Stop mark and gap as 1..AMUSANT_LONG_STOP_WORDS_MAX words (no zero duration inside a word). Returns the count. */
size_t amusant_long_stop_words(const amusant_long_proto_t *p, uint32_t out[AMUSANT_LONG_STOP_WORDS_MAX]);
/* The word sequence the composite encoder emits: header, one word per bit (LSB first), stop words. Returns the count,
 * 0 if cap is too small or the frame is unknown. Used by tests as the reference; the device builds the same sequence
 * from the three sub-encoders. */
size_t amusant_long_expand(const amusant_long_frame_t *f, uint32_t *words, size_t cap);
/* What the ESP composite encoder is built from (the runner fills it; handles are opaque to this file). */
typedef struct {
    void *hdr_enc, *bytes_enc, *stop_enc;      /* the composite owns them once new_composite succeeded */
    uint32_t header_word;
    uint32_t stop_words[AMUSANT_LONG_STOP_WORDS_MAX];
    size_t n_stop;
    uint8_t *payload;                          /* internal-RAM copy, valid until the transmission ended */
    size_t len;
} amusant_long_plan_t;
/* The RMT side, as calls the host tests can fail one by one. Handles are opaque. Every call returns AMUSANT_OK or an error. */
typedef struct {
    amusant_status_t (*set_carrier)(void *c, uint32_t hz, uint8_t duty_pct);
    void *(*alloc)(void *c, size_t n);      /* internal RAM, 8-bit capable; NULL on failure */
    void (*release)(void *c, void *p);
    amusant_status_t (*new_copy)(void *c, void **enc);
    amusant_status_t (*new_bytes)(void *c, uint32_t bit0, uint32_t bit1, void **enc); /* LSB first */
    amusant_status_t (*new_composite)(void *c, amusant_long_plan_t *plan, void **enc);
    amusant_status_t (*transmit)(void *c, void *enc, const uint8_t *payload, size_t len);
    amusant_status_t (*wait)(void *c, uint32_t timeout_ms);
    void (*stop)(void *c);                  /* stop any transmission still running (called before the payload copy is freed) */
    void (*del_encoder)(void *c, void *enc);
    void *ctx;
} amusant_long_tx_ops_t;
/* Sends one built-in frame: carrier, payload copy, encoders, transmit, wait; everything allocated is released on every
 * path (a failed step releases exactly what the earlier steps made). AMUSANT_OK when the transmission finished,
 * AMUSANT_INVALID for an unknown ref, AMUSANT_RESOURCE_LOW for an allocation failure, else the failing call's status. */
amusant_status_t amusant_long_tx_run(const amusant_long_tx_ops_t *ops, uint16_t ref, uint32_t timeout_ms);
/* Shared encoder path for both built-in frames and task 24 learned long frames: validates proto/length before any RMT
 * call, then runs carrier, payload copy, composite encoder, transmit, wait and cleanup. */
amusant_status_t amusant_long_tx_run_bytes(const amusant_long_tx_ops_t *ops, uint8_t proto, const uint8_t *bytes,
                                           size_t len, uint32_t timeout_ms);
#ifdef __cplusplus
}
#endif
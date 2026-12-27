/*
 * Amusant v2: NEC infrared codec (host-testable, no ESP-IDF).
 * Compiled only with CONFIG_AMUSANT_IR (components/amusant/CMakeLists.txt).
 */
#include "amusant_nec.h"

#include <string.h>

static const char *const k_result_names[AMUSANT_NEC_RESULT_COUNT_] = {
    "ok", "repeat_only", "empty", "bad_length", "bad_leader", "bad_bit", "bad_stop", "bad_check", "bad_level", "bad_arg",
};

const char *amusant_nec_result_name(amusant_nec_result_t r)
{
    return ((int)r >= 0 && r < AMUSANT_NEC_RESULT_COUNT_) ? k_result_names[r] : "bad_arg";
}

static bool in_window(uint32_t v, uint32_t lo, uint32_t hi)
{
    return v >= lo && v <= hi;
}

bool amusant_nec_frame_valid(const amusant_nec_frame_t *f)
{
    if (!f) {
        return false;
    }
    if (f->variant == AMUSANT_NEC_STANDARD) {
        return f->address <= 0xFFu;
    }
    if (f->variant == AMUSANT_NEC_EXTENDED) {
        uint8_t lo = (uint8_t)(f->address & 0xFFu);
        uint8_t hi = (uint8_t)(f->address >> 8);
        return hi != (uint8_t)~lo;
    }
    return false;
}

bool amusant_frame_is_long_ref(const amusant_nec_frame_t *f)
{
    return f && f->variant == AMUSANT_FRAME_LONG_REF && f->command == 0 && (f->address >> 8) == AMUSANT_LONG_PROTO_HITACHI_AC344 &&
           (f->address & 0xFFu) >= 1u && (f->address & 0xFFu) <= AMUSANT_LONG_ID_MAX;
}
amusant_nec_frame_t amusant_frame_make_long_ref(uint8_t protocol, uint8_t id)
{
    amusant_nec_frame_t f = {.address = (uint16_t)((uint16_t)protocol << 8 | id), .command = 0, .variant = AMUSANT_FRAME_LONG_REF};
    return f;
}
#if CONFIG_AMUSANT_IR_LEARN_LONG
#define AMUSANT_NEC_LONG_LEARNED_SLOTS 4u
bool amusant_frame_is_long_learned(const amusant_nec_frame_t *f)
{
    uint8_t slot = f ? (uint8_t)(f->address & 0xFFu) : 0u;
    uint8_t proto = f ? (uint8_t)(f->address >> 8) : 0u;
    return f && f->variant == AMUSANT_FRAME_LONG_LEARNED && proto == AMUSANT_LONG_PROTO_HITACHI_AC344 &&
           slot >= 1u && slot <= AMUSANT_NEC_LONG_LEARNED_SLOTS && f->command > 0u && f->command <= 64u;
}
amusant_nec_frame_t amusant_frame_make_long_learned(uint8_t protocol, uint8_t slot_id, uint8_t len)
{
    amusant_nec_frame_t f = {
        .address = (uint16_t)((uint16_t)protocol << 8 | slot_id),
        .command = len,
        .variant = AMUSANT_FRAME_LONG_LEARNED,
    };
    return f;
}
#endif
bool amusant_frame_holdable(const amusant_nec_frame_t *f)
{
#if CONFIG_AMUSANT_IR_LEARN_LONG
    return amusant_nec_frame_valid(f) || amusant_frame_is_long_ref(f) || amusant_frame_is_long_learned(f);
#else
    return amusant_nec_frame_valid(f) || amusant_frame_is_long_ref(f);
#endif
}
static uint32_t frame_bits(const amusant_nec_frame_t *f)
{
    uint32_t addr16;
    if (f->variant == AMUSANT_NEC_STANDARD) {
        uint8_t a = (uint8_t)f->address;
        addr16 = (uint32_t)a | ((uint32_t)(uint8_t)~a << 8);
    } else {
        addr16 = f->address;
    }
    return addr16 | ((uint32_t)f->command << 16) | ((uint32_t)(uint8_t)~f->command << 24);
}

amusant_nec_result_t amusant_nec_decode(const amusant_ir_pulse_t *p, size_t n, amusant_nec_frame_t *out)
{
    if (!p || !out) {
        return AMUSANT_NEC_BAD_ARG;
    }
    memset(out, 0, sizeof(*out));
    if (n == 0) {
        return AMUSANT_NEC_EMPTY;
    }
    if (n != AMUSANT_NEC_FRAME_PAIRS && n != AMUSANT_NEC_REPEAT_PAIRS) {
        return AMUSANT_NEC_BAD_LENGTH;
    }
    if (!in_window(p[0].mark_us, AMUSANT_NEC_LEADER_MARK_MIN, AMUSANT_NEC_LEADER_MARK_MAX)) {
        return AMUSANT_NEC_BAD_LEADER;
    }
    if (n == AMUSANT_NEC_REPEAT_PAIRS) {
        if (!in_window(p[0].space_us, AMUSANT_NEC_REPEAT_SPACE_MIN, AMUSANT_NEC_REPEAT_SPACE_MAX)) {
            return AMUSANT_NEC_BAD_LEADER;
        }
        if (!in_window(p[1].mark_us, AMUSANT_NEC_BIT_MARK_MIN, AMUSANT_NEC_BIT_MARK_MAX)) {
            return AMUSANT_NEC_BAD_STOP;
        }
        return AMUSANT_NEC_REPEAT_ONLY;
    }
    if (!in_window(p[0].space_us, AMUSANT_NEC_LEADER_SPACE_MIN, AMUSANT_NEC_LEADER_SPACE_MAX)) {
        return AMUSANT_NEC_BAD_LEADER;
    }
    uint32_t bits = 0;
    for (unsigned i = 0; i < 32; i++) {
        const amusant_ir_pulse_t *b = &p[1 + i];
        if (!in_window(b->mark_us, AMUSANT_NEC_BIT_MARK_MIN, AMUSANT_NEC_BIT_MARK_MAX)) {
            return AMUSANT_NEC_BAD_BIT;
        }
        if (in_window(b->space_us, AMUSANT_NEC_ONE_SPACE_MIN, AMUSANT_NEC_ONE_SPACE_MAX)) {
            bits |= 1u << i; /* LSB first */
        } else if (!in_window(b->space_us, AMUSANT_NEC_ZERO_SPACE_MIN, AMUSANT_NEC_ZERO_SPACE_MAX)) {
            return AMUSANT_NEC_BAD_BIT;
        }
    }
    if (!in_window(p[33].mark_us, AMUSANT_NEC_BIT_MARK_MIN, AMUSANT_NEC_BIT_MARK_MAX)) {
        return AMUSANT_NEC_BAD_STOP;
    }
    uint8_t a0 = (uint8_t)bits;
    uint8_t a1 = (uint8_t)(bits >> 8);
    uint8_t c0 = (uint8_t)(bits >> 16);
    uint8_t c1 = (uint8_t)(bits >> 24);
    if (c1 != (uint8_t)~c0) {
        return AMUSANT_NEC_BAD_CHECK;
    }
    if (a1 == (uint8_t)~a0) {
        out->variant = AMUSANT_NEC_STANDARD;
        out->address = a0;
    } else {
        out->variant = AMUSANT_NEC_EXTENDED;
        out->address = (uint16_t)(a0 | (uint16_t)a1 << 8);
    }
    out->command = c0;
    return AMUSANT_NEC_OK;
}

size_t amusant_nec_encode_pulses(const amusant_nec_frame_t *f, amusant_ir_pulse_t *out, size_t cap)
{
    if (!out || cap < AMUSANT_NEC_FRAME_PAIRS || !amusant_nec_frame_valid(f)) {
        return 0;
    }
    uint32_t bits = frame_bits(f);
    out[0] = (amusant_ir_pulse_t){AMUSANT_NEC_LEADER_MARK_US, AMUSANT_NEC_LEADER_SPACE_US};
    for (unsigned i = 0; i < 32; i++) {
        out[1 + i] = (amusant_ir_pulse_t){AMUSANT_NEC_BIT_MARK_US,
                                          (bits >> i) & 1u ? AMUSANT_NEC_ONE_SPACE_US : AMUSANT_NEC_ZERO_SPACE_US};
    }
    out[33] = (amusant_ir_pulse_t){AMUSANT_NEC_BIT_MARK_US, 0};
    return AMUSANT_NEC_FRAME_PAIRS;
}

uint32_t amusant_rmt_word(uint32_t d0, bool l0, uint32_t d1, bool l1)
{
    if (d0 > AMUSANT_RMT_DURATION_MAX) {
        d0 = AMUSANT_RMT_DURATION_MAX;
    }
    if (d1 > AMUSANT_RMT_DURATION_MAX) {
        d1 = AMUSANT_RMT_DURATION_MAX;
    }
    return d0 | (uint32_t)(l0 ? 1u : 0u) << 15 | d1 << 16 | (uint32_t)(l1 ? 1u : 0u) << 31;
}

typedef struct {
    uint32_t *words;
    size_t cap;
    size_t n;
    bool overflow;
} tx_buf_t;

static void emit(tx_buf_t *b, uint32_t w)
{
    if (b->n >= b->cap) {
        b->overflow = true;
        return;
    }
    b->words[b->n++] = w;
}

/* A mark followed by `space` microseconds of carrier-off. A space longer than
 * one half-word continues in idle words with both halves at level 0 and both
 * durations non-zero (a zero duration would end the transmission early). */
static void emit_mark_space(tx_buf_t *b, uint32_t mark, uint32_t space)
{
    uint32_t first = space > AMUSANT_RMT_DURATION_MAX ? AMUSANT_RMT_DURATION_MAX : space;
    emit(b, amusant_rmt_word(mark, true, first, false));
    uint32_t rest = space - first;
    while (rest > 0) {
        uint32_t d0;
        uint32_t d1;
        if (rest > 2u * AMUSANT_RMT_DURATION_MAX) {
            d0 = d1 = AMUSANT_RMT_DURATION_MAX;
        } else {
            d0 = (rest + 1u) / 2u;
            d1 = rest - d0;
            if (d1 == 0) {
                d1 = 1; /* rest == 1: one extra microsecond of idle */
            }
        }
        emit(b, amusant_rmt_word(d0, false, d1, false));
        rest = rest > d0 + d1 ? rest - d0 - d1 : 0;
    }
}

int amusant_nec_build_tx(const amusant_nec_frame_t *f, unsigned repeats, uint32_t *words, size_t cap)
{
    if (!words || !amusant_nec_frame_valid(f) || repeats > AMUSANT_NEC_MAX_REPEATS) {
        return -1;
    }
    tx_buf_t b = {.words = words, .cap = cap < AMUSANT_IR_TX_MAX_WORDS ? cap : AMUSANT_IR_TX_MAX_WORDS};
    uint32_t bits = frame_bits(f);
    uint32_t used = AMUSANT_NEC_LEADER_MARK_US + AMUSANT_NEC_LEADER_SPACE_US;
    emit(&b, amusant_rmt_word(AMUSANT_NEC_LEADER_MARK_US, true, AMUSANT_NEC_LEADER_SPACE_US, false));
    for (unsigned i = 0; i < 32; i++) {
        uint32_t space = (bits >> i) & 1u ? AMUSANT_NEC_ONE_SPACE_US : AMUSANT_NEC_ZERO_SPACE_US;
        emit(&b, amusant_rmt_word(AMUSANT_NEC_BIT_MARK_US, true, space, false));
        used += AMUSANT_NEC_BIT_MARK_US + space;
    }
    used += AMUSANT_NEC_BIT_MARK_US;
    emit_mark_space(&b, AMUSANT_NEC_BIT_MARK_US, repeats ? AMUSANT_NEC_PERIOD_US - used : 0);
    const uint32_t rep_used = AMUSANT_NEC_LEADER_MARK_US + AMUSANT_NEC_REPEAT_SPACE_US + AMUSANT_NEC_BIT_MARK_US;
    for (unsigned r = 0; r < repeats; r++) {
        emit(&b, amusant_rmt_word(AMUSANT_NEC_LEADER_MARK_US, true, AMUSANT_NEC_REPEAT_SPACE_US, false));
        emit_mark_space(&b, AMUSANT_NEC_BIT_MARK_US, r + 1 < repeats ? AMUSANT_NEC_PERIOD_US - rep_used : 0);
    }
    return b.overflow ? -1 : (int)b.n;
}

size_t amusant_ir_rx_to_pulses(const uint32_t *words, size_t n, bool mark_level, amusant_ir_pulse_t *out, size_t cap,
                               amusant_nec_result_t *err)
{
    amusant_nec_result_t dummy;
    if (!err) {
        err = &dummy;
    }
    *err = AMUSANT_NEC_OK;
    if (!words || !out) {
        *err = AMUSANT_NEC_BAD_ARG;
        return 0;
    }
    size_t pairs = 0;
    for (size_t i = 0; i < n; i++) {
        uint32_t w = words[i];
        uint32_t d0 = w & 0x7FFFu;
        bool l0 = (w >> 15) & 1u;
        uint32_t d1 = (w >> 16) & 0x7FFFu;
        bool l1 = (w >> 31) & 1u;
        if (d0 == 0 || l0 != mark_level || (d1 != 0 && l1 == mark_level)) {
            *err = AMUSANT_NEC_BAD_LEVEL;
            return 0;
        }
        if (pairs >= cap) {
            *err = AMUSANT_NEC_BAD_LENGTH;
            return 0;
        }
        out[pairs++] = (amusant_ir_pulse_t){(uint16_t)d0, (uint16_t)d1};
        if (d1 == 0) {
            if (i + 1 != n) {
                *err = AMUSANT_NEC_BAD_LENGTH; /* symbols after the end of the signal */
                return 0;
            }
            break;
        }
    }
    if (pairs == 0) {
        *err = AMUSANT_NEC_EMPTY;
    }
    return pairs;
}

uint16_t amusant_nec_fingerprint(const amusant_nec_frame_t *f)
{
    if (!f) {
        return 0;
    }
    const uint8_t bytes[4] = {f->variant, (uint8_t)f->address, (uint8_t)(f->address >> 8), f->command};
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < sizeof(bytes); i++) {
        h ^= bytes[i];
        h *= 16777619u;
    }
    return (uint16_t)(h ^ (h >> 16));
}

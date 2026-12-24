/*
 * Amusant v2: the send-and-capture comparator (host-testable, no ESP-IDF).
 * Compiled only with CONFIG_AMUSANT_IR_EXT_TX and CONFIG_AMUSANT_IR_EXT_RX (components/amusant/CMakeLists.txt).
 */
#include "amusant_ir_sendcap.h"

#include <stdio.h>
#include <string.h>

uint32_t amusant_sendcap_tol_us(uint32_t nominal_us)
{
    uint32_t pct = nominal_us * AMUSANT_SENDCAP_TOL_PCT / 100u;
    return pct > AMUSANT_SENDCAP_TOL_MIN_US ? pct : AMUSANT_SENDCAP_TOL_MIN_US;
}

const char *amusant_sendcap_mismatch_name(amusant_sendcap_mismatch_t m)
{
    switch (m) {
    case AMUSANT_SENDCAP_OK: return "none";
    case AMUSANT_SENDCAP_NO_CAPTURE: return "no_capture";
    case AMUSANT_SENDCAP_BAD_LEVEL: return "bad_level";
    case AMUSANT_SENDCAP_LENGTH: return "length";
    case AMUSANT_SENDCAP_DECODE: return "decode";
    case AMUSANT_SENDCAP_ADDRESS: return "address";
    case AMUSANT_SENDCAP_COMMAND: return "command";
    case AMUSANT_SENDCAP_BYTE: return "byte";
    case AMUSANT_SENDCAP_TIMING: return "timing";
    case AMUSANT_SENDCAP_UNSUPPORTED: return "unsupported";
    }
    return "invalid";
}

const char *amusant_sendcap_elem_name(amusant_sendcap_elem_t e)
{
    switch (e) {
    case AMUSANT_SENDCAP_E_HDR_MARK: return "hdr_mark";
    case AMUSANT_SENDCAP_E_HDR_SPACE: return "hdr_space";
    case AMUSANT_SENDCAP_E_BIT_MARK: return "bit_mark";
    case AMUSANT_SENDCAP_E_BIT_SPACE: return "bit_space";
    case AMUSANT_SENDCAP_E_STOP_MARK: return "stop_mark";
    }
    return "invalid";
}

/* ------------------------------------------------------------ pairs */

/* The captured symbols as pairs: a word is a mark then a space (amusant_ir_rx_to_pulses); a space of 0 ends the signal. */
typedef struct {
    const uint32_t *w;
    size_t n;
    bool mark_level;
} cap_t;

/* Number of pairs, or -1 for a wrong polarity or symbols after the end. */
static int cap_pairs(const cap_t *c)
{
    size_t pairs = 0;
    for (size_t i = 0; i < c->n; i++) {
        uint32_t w = c->w[i];
        uint32_t d0 = w & 0x7FFFu, d1 = (w >> 16) & 0x7FFFu;
        bool l0 = (w >> 15) & 1u, l1 = (w >> 31) & 1u;
        if (d0 == 0 || l0 != c->mark_level || (d1 != 0 && l1 == c->mark_level)) {
            return -1;
        }
        pairs++;
        if (d1 == 0) {
            if (i + 1 != c->n) {
                return -1;
            }
            break;
        }
    }
    return (int)pairs;
}

static void cap_pair(const cap_t *c, size_t i, uint32_t *mark, uint32_t *space)
{
    *mark = c->w[i] & 0x7FFFu;
    *space = (c->w[i] >> 16) & 0x7FFFu;
}

/* ------------------------------------------------------------ expected shape */

typedef struct {
    uint16_t hdr_mark, hdr_space, bit_mark, zero, one, stop_mark;
    uint16_t pairs; /* header + bits + stop */
} shape_t;

/* The nominal mark, space and element of pair i of the sent frame. `bits` holds the sent data bits LSB first, one per byte
 * position (bit k of the frame = (bits[k / 8] >> (k % 8)) & 1); the last pair is the stop mark (its space is the idle). */
static void expect_pair(const shape_t *s, const uint8_t *bits, size_t i, uint32_t *mark, uint32_t *space, amusant_sendcap_elem_t *em,
                        amusant_sendcap_elem_t *es)
{
    if (i == 0) {
        *mark = s->hdr_mark;
        *space = s->hdr_space;
        *em = AMUSANT_SENDCAP_E_HDR_MARK;
        *es = AMUSANT_SENDCAP_E_HDR_SPACE;
    } else if (i + 1 == s->pairs) {
        *mark = s->stop_mark;
        *space = 0; /* idle after the last mark: not compared */
        *em = AMUSANT_SENDCAP_E_STOP_MARK;
        *es = AMUSANT_SENDCAP_E_BIT_SPACE;
    } else {
        size_t k = i - 1;
        *mark = s->bit_mark;
        *space = ((bits[k / 8] >> (k % 8)) & 1u) ? s->one : s->zero;
        *em = AMUSANT_SENDCAP_E_BIT_MARK;
        *es = AMUSANT_SENDCAP_E_BIT_SPACE;
    }
}

static void note_timing(amusant_sendcap_result_t *r, size_t i, uint32_t measured, uint32_t nominal, amusant_sendcap_elem_t e)
{
    int32_t dev = (int32_t)measured - (int32_t)nominal;
    int32_t adev = dev < 0 ? -dev : dev;
    int32_t aworst = r->worst_dev_us < 0 ? -r->worst_dev_us : r->worst_dev_us;
    if (adev > aworst) {
        r->worst_dev_us = dev;
        r->worst_index = (uint16_t)i;
    }
    uint32_t tol = amusant_sendcap_tol_us(nominal);
    if ((uint32_t)adev > tol) {
        if (r->timing_fails == 0) {
            r->index = (uint16_t)i;
            r->elem = e;
            r->measured_us = (int32_t)measured;
            r->nominal_us = (int32_t)nominal;
            r->tol_us = (int32_t)tol;
        }
        r->timing_fails++;
    }
}

static void min_max(uint16_t *lo, uint16_t *hi, uint32_t v)
{
    if (v > 0xFFFFu) {
        v = 0xFFFFu;
    }
    if (*hi == 0 || v < *lo) {
        *lo = (uint16_t)v;
    }
    if (v > *hi) {
        *hi = (uint16_t)v;
    }
}

/* Timing over every pair against the sent frame's own nominal sequence, plus the measured ranges. */
static void compare_timing(const cap_t *c, size_t pairs, const shape_t *s, const uint8_t *bits, amusant_sendcap_result_t *r)
{
    const uint32_t mid = ((uint32_t)s->zero + s->one) / 2u;
    for (size_t i = 0; i < pairs; i++) {
        uint32_t m, sp, nm, ns;
        amusant_sendcap_elem_t em, es;
        cap_pair(c, i, &m, &sp);
        if (i < s->pairs) {
            expect_pair(s, bits, i, &nm, &ns, &em, &es);
            note_timing(r, i, m, nm, em);
            if (ns != 0 && sp != 0) {
                note_timing(r, i, sp, ns, es);
            } else if (ns != 0 && sp == 0) {
                note_timing(r, i, 0, ns, es); /* the signal ended where a space was due */
            }
        }
        if (i == 0) {
            r->hdr_mark_us = (uint16_t)(m > 0xFFFFu ? 0xFFFFu : m);
            r->hdr_space_us = (uint16_t)(sp > 0xFFFFu ? 0xFFFFu : sp);
        } else if (i + 1 < pairs) {
            min_max(&r->mark_min_us, &r->mark_max_us, m);
            min_max(sp < mid ? &r->zero_min_us : &r->one_min_us, sp < mid ? &r->zero_max_us : &r->one_max_us, sp);
        }
    }
}

static void init_result(amusant_sendcap_result_t *r, uint8_t proto, size_t expect_pairs)
{
    memset(r, 0, sizeof(*r));
    r->proto = proto;
    r->expect_pairs = (uint16_t)expect_pairs;
}

/* Common front of both comparisons: capture, polarity and length. Returns the pair count, or -1 with the mismatch set. */
static int front(const cap_t *c, amusant_sendcap_result_t *r)
{
    if (c->w) {
        r->symbols = (uint16_t)(c->n > 0xFFFFu ? 0xFFFFu : c->n);
        for (size_t i = 0; i < c->n && i < AMUSANT_SENDCAP_RAW_PAIRS; i++) {
            r->raw[i][0] = (uint16_t)(c->w[i] & 0x7FFFu);
            r->raw[i][1] = (uint16_t)((c->w[i] >> 16) & 0x7FFFu);
        }
    }
    if (!c->w || c->n == 0) {
        r->mismatch = AMUSANT_SENDCAP_NO_CAPTURE;
        return -1;
    }
    int pairs = cap_pairs(c);
    if (pairs < 0) {
        r->mismatch = AMUSANT_SENDCAP_BAD_LEVEL;
        return -1;
    }
    r->pairs = (uint16_t)pairs;
    if ((uint16_t)pairs != r->expect_pairs) {
        r->mismatch = AMUSANT_SENDCAP_LENGTH;
        return -1;
    }
    return pairs;
}

/* A failed front still reports what was captured (header and ranges), so a wrong length can be read. */
static void timing_of_whatever(const cap_t *c, size_t pairs, const shape_t *s, const uint8_t *bits, amusant_sendcap_result_t *r)
{
    if (pairs > 0) {
        /* ranges only: the comparison against the sent sequence would be meaningless for a different length */
        amusant_sendcap_result_t scratch;
        memset(&scratch, 0, sizeof(scratch));
        compare_timing(c, pairs, s, bits, &scratch);
        r->hdr_mark_us = scratch.hdr_mark_us;
        r->hdr_space_us = scratch.hdr_space_us;
        r->mark_min_us = scratch.mark_min_us;
        r->mark_max_us = scratch.mark_max_us;
        r->zero_min_us = scratch.zero_min_us;
        r->zero_max_us = scratch.zero_max_us;
        r->one_min_us = scratch.one_min_us;
        r->one_max_us = scratch.one_max_us;
    }
}

/* ------------------------------------------------------------ NEC */

void amusant_sendcap_compare_nec(const uint32_t *words, size_t n, bool mark_level, const amusant_nec_frame_t *sent,
                                 amusant_sendcap_result_t *out)
{
    amusant_sendcap_result_t *r = out;
    init_result(r, 0, AMUSANT_SENDCAP_NEC_PAIRS);
    amusant_ir_pulse_t nominal[AMUSANT_SENDCAP_NEC_PAIRS];
    if (!sent || amusant_nec_encode_pulses(sent, nominal, AMUSANT_SENDCAP_NEC_PAIRS) != AMUSANT_SENDCAP_NEC_PAIRS) {
        r->mismatch = AMUSANT_SENDCAP_UNSUPPORTED;
        return;
    }
    r->tag_sent = amusant_nec_fingerprint(sent);
    cap_t c = {words, n, mark_level};
    /* the sent bits, LSB first per byte: address (+ inverse or high byte), command, inverse */
    uint8_t bits[4];
    memset(bits, 0, sizeof(bits));
    /* pair 0 is the header, pair k + 1 carries data bit k (its space says 0 or 1) */
    for (unsigned k = 0; k < 32; k++) {
        if (nominal[k + 1].space_us >= AMUSANT_NEC_ONE_SPACE_US) {
            bits[k / 8] |= (uint8_t)(1u << (k % 8));
        }
    }
    shape_t s = {AMUSANT_NEC_LEADER_MARK_US, AMUSANT_NEC_LEADER_SPACE_US, AMUSANT_NEC_BIT_MARK_US,
                 AMUSANT_NEC_ZERO_SPACE_US,  AMUSANT_NEC_ONE_SPACE_US,   AMUSANT_NEC_BIT_MARK_US, AMUSANT_SENDCAP_NEC_PAIRS};
    int pairs = front(&c, r);
    if (pairs < 0) {
        timing_of_whatever(&c, r->pairs, &s, bits, r);
        return;
    }
    amusant_ir_pulse_t got[AMUSANT_SENDCAP_NEC_PAIRS];
    for (size_t i = 0; i < AMUSANT_SENDCAP_NEC_PAIRS; i++) {
        uint32_t m, sp;
        cap_pair(&c, i, &m, &sp);
        got[i] = (amusant_ir_pulse_t){(uint16_t)(m > 0xFFFFu ? 0xFFFFu : m), (uint16_t)(sp > 0xFFFFu ? 0xFFFFu : sp)};
    }
    amusant_nec_frame_t dec;
    memset(&dec, 0, sizeof(dec));
    amusant_nec_result_t dr = amusant_nec_decode(got, AMUSANT_SENDCAP_NEC_PAIRS, &dec);
    compare_timing(&c, (size_t)pairs, &s, bits, r);
    if (dr != AMUSANT_NEC_OK) {
        r->mismatch = AMUSANT_SENDCAP_DECODE;
    } else {
        r->tag_cap = amusant_nec_fingerprint(&dec);
        if (dec.address != sent->address) {
            r->mismatch = AMUSANT_SENDCAP_ADDRESS;
        } else if (dec.command != sent->command) {
            r->mismatch = AMUSANT_SENDCAP_COMMAND;
        }
    }
    if (r->mismatch == AMUSANT_SENDCAP_OK && r->timing_fails) {
        r->mismatch = AMUSANT_SENDCAP_TIMING;
    }
    r->pass = r->mismatch == AMUSANT_SENDCAP_OK;
}

/* ------------------------------------------------------------ long frames */

#if CONFIG_AMUSANT_IR_PRESETS
void amusant_sendcap_compare_long(const uint32_t *words, size_t n, bool mark_level, const amusant_long_frame_t *sent,
                                  amusant_sendcap_result_t *out)
{
    amusant_sendcap_result_t *r = out;
    const amusant_long_proto_t *p = sent ? amusant_long_proto(sent->proto) : NULL;
    if (!p || !sent->bytes || p->payload_len > AMUSANT_LONG_PAYLOAD_MAX) {
        init_result(r, sent ? sent->proto : 0, 0);
        r->mismatch = AMUSANT_SENDCAP_UNSUPPORTED;
        return;
    }
    const size_t nbits = (size_t)p->payload_len * 8u;
    init_result(r, p->proto, nbits + 2u);
    shape_t s = {p->hdr_mark_us, p->hdr_space_us, p->bit_mark_us, p->zero_space_us, p->one_space_us, p->stop_mark_us,
                 (uint16_t)(nbits + 2u)};
    cap_t c = {words, n, mark_level};
    int pairs = front(&c, r);
    if (pairs < 0) {
        timing_of_whatever(&c, r->pairs, &s, sent->bytes, r);
        return;
    }
    /* decode the captured bytes: a space nearer to the one-space than to the zero-space is a 1, LSB first */
    const uint32_t mid = ((uint32_t)p->zero_space_us + p->one_space_us) / 2u;
    for (size_t b = 0; b < p->payload_len && r->mismatch == AMUSANT_SENDCAP_OK; b++) {
        uint8_t got = 0;
        for (unsigned bit = 0; bit < 8; bit++) {
            uint32_t m, sp;
            cap_pair(&c, 1u + b * 8u + bit, &m, &sp);
            if (sp >= mid) {
                got |= (uint8_t)(1u << bit);
            }
        }
        if (got != sent->bytes[b]) {
            r->mismatch = AMUSANT_SENDCAP_BYTE;
            r->index = (uint16_t)b;
            r->expect_byte = sent->bytes[b];
            r->got_byte = got;
        }
    }
    amusant_sendcap_result_t t;
    memset(&t, 0, sizeof(t));
    compare_timing(&c, (size_t)pairs, &s, sent->bytes, &t);
    r->hdr_mark_us = t.hdr_mark_us;
    r->hdr_space_us = t.hdr_space_us;
    r->mark_min_us = t.mark_min_us;
    r->mark_max_us = t.mark_max_us;
    r->zero_min_us = t.zero_min_us;
    r->zero_max_us = t.zero_max_us;
    r->one_min_us = t.one_min_us;
    r->one_max_us = t.one_max_us;
    r->timing_fails = t.timing_fails;
    r->worst_dev_us = t.worst_dev_us;
    r->worst_index = t.worst_index;
    if (r->mismatch == AMUSANT_SENDCAP_OK && t.timing_fails) {
        r->mismatch = AMUSANT_SENDCAP_TIMING;
    }
    if (t.timing_fails && r->mismatch == AMUSANT_SENDCAP_TIMING) {
        r->index = t.index;
        r->elem = t.elem;
        r->measured_us = t.measured_us;
        r->nominal_us = t.nominal_us;
        r->tol_us = t.tol_us;
    }
    r->pass = r->mismatch == AMUSANT_SENDCAP_OK;
}

#endif

void amusant_sendcap_compare(const uint32_t *words, size_t n, bool mark_level, const amusant_nec_frame_t *sent,
                             amusant_sendcap_result_t *out)
{
    if (sent && amusant_frame_is_long_ref(sent)) {
#if CONFIG_AMUSANT_IR_PRESETS
        amusant_sendcap_compare_long(words, n, mark_level, amusant_long_find(sent->address), out);
#else
        init_result(out, 0, 0);
        out->mismatch = AMUSANT_SENDCAP_UNSUPPORTED; /* this image has no built-in long frames */
#endif
    } else {
        amusant_sendcap_compare_nec(words, n, mark_level, sent, out);
    }
}

/* ------------------------------------------------------------ text */

int amusant_sendcap_format(const amusant_sendcap_result_t *r, char *buf, unsigned cap)
{
    if (!buf || cap == 0) {
        return 0;
    }
    if (!r) {
        return snprintf(buf, cap, "verdict=FAIL first=invalid");
    }
    const char *proto = r->proto == 0 ? "NEC" : r->proto == AMUSANT_LONG_PROTO_HITACHI_AC344 ? "AC344" : "long";
    int len = snprintf(buf, cap, "%s verdict=%s pairs=%u/%u", proto, r->pass ? "PASS" : "FAIL", (unsigned)r->pairs,
                       (unsigned)r->expect_pairs);
    if (len < 0 || (unsigned)len >= cap) {
        return len;
    }
    unsigned used = (unsigned)len;
#define APPEND(...)                                                                \
    do {                                                                           \
        if (used < cap - 1) {                                                      \
            int n_ = snprintf(buf + used, cap - used, __VA_ARGS__);                \
            used = (n_ < 0 || (unsigned)n_ >= cap - used) ? cap - 1 : used + (unsigned)n_; \
        }                                                                          \
    } while (0)
    if (!r->pass) {
        APPEND(" first=%s", amusant_sendcap_mismatch_name(r->mismatch));
        if (r->mismatch == AMUSANT_SENDCAP_BYTE) {
            APPEND("[byte %u: sent 0x%02X got 0x%02X]", (unsigned)r->index, (unsigned)r->expect_byte, (unsigned)r->got_byte);
        } else if (r->mismatch == AMUSANT_SENDCAP_TIMING) {
            APPEND("[pair %u %s: got %d us, nominal %d us, tol %d us]", (unsigned)r->index, amusant_sendcap_elem_name(r->elem),
                   (int)r->measured_us, (int)r->nominal_us, (int)r->tol_us);
        } else if (r->mismatch == AMUSANT_SENDCAP_LENGTH) {
            APPEND("[got %u pairs, sent %u]", (unsigned)r->pairs, (unsigned)r->expect_pairs);
        }
    }
    if (r->proto == 0 && r->tag_sent) {
        APPEND(" tag_sent=%04x tag_cap=%04x", (unsigned)r->tag_sent, (unsigned)r->tag_cap);
    }
    if (r->pairs) {
        APPEND(" hdr=%u/%u mark=[%u..%u] zero=[%u..%u] one=[%u..%u] worst=%+dus@%u fails=%u tol=max(%u%%,%uus) gap=n/a", (unsigned)r->hdr_mark_us,
               (unsigned)r->hdr_space_us, (unsigned)r->mark_min_us, (unsigned)r->mark_max_us, (unsigned)r->zero_min_us,
               (unsigned)r->zero_max_us, (unsigned)r->one_min_us, (unsigned)r->one_max_us, (int)r->worst_dev_us,
               (unsigned)r->worst_index, (unsigned)r->timing_fails, AMUSANT_SENDCAP_TOL_PCT, AMUSANT_SENDCAP_TOL_MIN_US);
    }
#undef APPEND
    return (int)used;
}

int amusant_sendcap_format_raw(const amusant_sendcap_result_t *r, char *buf, unsigned cap)
{
    if (!buf || cap == 0) {
        return 0;
    }
    int w = snprintf(buf, cap, "first=[");
    if (!r || w < 0 || (unsigned)w >= cap) {
        return w;
    }
    unsigned used = (unsigned)w;
    size_t shown = r->symbols < AMUSANT_SENDCAP_RAW_PAIRS ? r->symbols : AMUSANT_SENDCAP_RAW_PAIRS;
    for (size_t i = 0; i < shown && used < cap - 1; i++) {
        int k = snprintf(buf + used, cap - used, "%s%u:%u", i ? "," : "", (unsigned)r->raw[i][0], (unsigned)r->raw[i][1]);
        used = (k < 0 || (unsigned)k >= cap - used) ? cap - 1 : used + (unsigned)k;
    }
    if (used < cap - 1) {
        int k = snprintf(buf + used, cap - used, "] symbols=%u", (unsigned)r->symbols);
        used = (k < 0 || (unsigned)k >= cap - used) ? cap - 1 : used + (unsigned)k;
    }
    return (int)used;
}

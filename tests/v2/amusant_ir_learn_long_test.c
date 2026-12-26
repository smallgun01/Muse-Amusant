/*
 * Host tests for task 24 learned long-frame decoder & validator (CONFIG_AMUSANT_IR_LEARN_LONG).
 * Covers requirements 4.16-4.19 and design.md section 11.6 (core decoder, bounds, checksums,
 * hex readback formatter, and shared amusant_long_tx_run_bytes encoder path).
 */
#include "amusant_ir_learn_long.h"
#include "amusant_ir_long.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_checks;
static int g_fails;

#define CHECK(cond, msg)                                                                   \
    do {                                                                                   \
        g_checks++;                                                                        \
        if (!(cond)) {                                                                     \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, (msg));               \
            g_fails++;                                                                     \
        }                                                                                  \
    } while (0)

/* Active-low RMT word builder matching IRM-3638N3 receiver output (mark_level = 0). */
static uint32_t rx_word(uint32_t mark_us, uint32_t space_us)
{
    return amusant_rmt_word(mark_us, false, space_us, true);
}

/* Builds a 346-pair HITACHI_AC344 capture from 43 payload bytes with selectable timings. */
static size_t build_ac344_rx(const uint8_t bytes[43], uint32_t *out, size_t cap,
                             uint32_t hm, uint32_t hs, uint32_t bm, uint32_t zs, uint32_t os, uint32_t sm)
{
    if (cap < 346u) {
        return 0;
    }
    size_t n = 0;
    out[n++] = rx_word(hm, hs);
    for (size_t i = 0; i < 43u; i++) {
        for (unsigned bit = 0; bit < 8u; bit++) {
            uint32_t sp = ((bytes[i] >> bit) & 1u) ? os : zs;
            out[n++] = rx_word(bm, sp);
        }
    }
    out[n++] = amusant_rmt_word(sm, false, 0u, true); /* end marker */
    return n;
}

/* Fake RMT ops table for testing shared amusant_long_tx_run_bytes path. */
typedef struct {
    uint32_t carrier_hz;
    uint8_t duty_pct;
    size_t transmitted_len;
    uint8_t transmitted[AMUSANT_LONG_PAYLOAD_MAX];
    int calls_carrier, calls_alloc, calls_free, calls_transmit, calls_wait, calls_del;
    uint8_t buf[AMUSANT_LONG_PAYLOAD_MAX];
} fake_tx_t;

static amusant_status_t f_carrier(void *c, uint32_t hz, uint8_t duty)
{
    fake_tx_t *f = c;
    f->calls_carrier++;
    f->carrier_hz = hz;
    f->duty_pct = duty;
    return AMUSANT_OK;
}
static void *f_alloc(void *c, size_t n)
{
    fake_tx_t *f = c;
    f->calls_alloc++;
    return n <= sizeof(f->buf) ? f->buf : NULL;
}
static void f_release(void *c, void *p)
{
    (void)p;
    ((fake_tx_t *)c)->calls_free++;
}
static int g_enc_tok = 1;
static amusant_status_t f_new_copy(void *c, void **enc)
{
    (void)c;
    *enc = &g_enc_tok;
    return AMUSANT_OK;
}
static amusant_status_t f_new_bytes(void *c, uint32_t b0, uint32_t b1, void **enc)
{
    (void)c;
    (void)b0;
    (void)b1;
    *enc = &g_enc_tok;
    return AMUSANT_OK;
}
static amusant_status_t f_new_comp(void *c, amusant_long_plan_t *p, void **enc)
{
    (void)c;
    (void)p;
    *enc = &g_enc_tok;
    return AMUSANT_OK;
}
static amusant_status_t f_tx(void *c, void *enc, const uint8_t *payload, size_t len)
{
    (void)enc;
    fake_tx_t *f = c;
    f->calls_transmit++;
    f->transmitted_len = len;
    if (len <= sizeof(f->transmitted)) {
        memcpy(f->transmitted, payload, len);
    }
    return AMUSANT_OK;
}
static amusant_status_t f_wait(void *c, uint32_t timeout_ms)
{
    (void)timeout_ms;
    ((fake_tx_t *)c)->calls_wait++;
    return AMUSANT_OK;
}
static void f_stop(void *c)
{
    (void)c;
}
static void f_del(void *c, void *enc)
{
    (void)enc;
    ((fake_tx_t *)c)->calls_del++;
}

int main(void)
{
    /* 1. Built-in AC344 ON & OFF synthesized nominal frames decode byte-identically. */
    const amusant_long_frame_t *on_ref = amusant_long_find((uint16_t)(AMUSANT_LONG_PROTO_HITACHI_AC344 << 8 | 1u));
    const amusant_long_frame_t *off_ref = amusant_long_find((uint16_t)(AMUSANT_LONG_PROTO_HITACHI_AC344 << 8 | 2u));
    CHECK(on_ref && off_ref, "built-in AC344 references must exist");

    uint32_t words[420];
    amusant_learnlong_frame_t dec;

    size_t n = build_ac344_rx(on_ref->bytes, words, 420, 3300, 1700, 400, 500, 1250, 400);
    CHECK(n == 346u, "nominal ON pair count");
    CHECK(amusant_learnlong_decode(words, n, false, &dec) == AMUSANT_LEARNLONG_OK, "nominal ON decode");
    CHECK(dec.proto == AMUSANT_LONG_PROTO_HITACHI_AC344 && dec.len == 43u, "nominal ON meta");
    CHECK(memcmp(dec.bytes, on_ref->bytes, 43u) == 0, "nominal ON bytes match");

    n = build_ac344_rx(off_ref->bytes, words, 420, 3300, 1700, 400, 500, 1250, 400);
    CHECK(amusant_learnlong_decode(words, n, false, &dec) == AMUSANT_LEARNLONG_OK, "nominal OFF decode");
    CHECK(memcmp(dec.bytes, off_ref->bytes, 43u) == 0, "nominal OFF bytes match");

    /* 2. Real RF09T1 + IRM-3638N3 timing profile (25 C + observed RF09T1 complement pairs 39/40 & 41/42). */
    uint8_t rf09[43];
    memcpy(rf09, on_ref->bytes, 43u);
    rf09[13] = 0x64u;
    rf09[14] = 0x9Bu; /* 25 C */
    rf09[39] = 0x04u;
    rf09[40] = 0xFBu;
    rf09[41] = 0xDCu;
    rf09[42] = 0x23u;
    n = build_ac344_rx(rf09, words, 420, 3460, 1642, 490, 420, 1200, 487);
    CHECK(amusant_learnlong_decode(words, n, false, &dec) == AMUSANT_LEARNLONG_OK, "RF09T1 RX timing decode");
    CHECK(memcmp(dec.bytes, rf09, 43u) == 0, "RF09T1 bytes match");

    /* 3. Wired-only hex readback formatting (req 4.19). */
    char hex[160];
    int hlen = amusant_learnlong_format_hex(&dec, hex, sizeof(hex));
    CHECK(hlen > 0 && strstr(hex, "proto=1 len=43 bytes=011000") == hex, "format_hex prefix");
    CHECK(strlen(hex) == (size_t)hlen && (size_t)hlen == strlen("proto=1 len=43 bytes=") + 86u, "format_hex length");
    CHECK(amusant_learnlong_format_hex(&dec, hex, 16u) == -1, "format_hex rejects small buffer");

    /* 4. Rejections: empty, bad arg, wrong polarity, trailing symbol after end marker. */
    CHECK(amusant_learnlong_decode(words, 0, false, &dec) == AMUSANT_LEARNLONG_EMPTY, "empty rejected");
    CHECK(amusant_learnlong_decode(NULL, 10, false, &dec) == AMUSANT_LEARNLONG_BAD_ARG, "NULL words rejected");
    CHECK(amusant_learnlong_decode(words, n, false, NULL) == AMUSANT_LEARNLONG_BAD_ARG, "NULL out rejected");
    CHECK(amusant_learnlong_decode(words, n, true, &dec) == AMUSANT_LEARNLONG_BAD_LEVEL, "wrong polarity rejected");

    words[n] = rx_word(400, 500);
    CHECK(amusant_learnlong_decode(words, n + 1, false, &dec) == AMUSANT_LEARNLONG_BAD_LEVEL, "symbol after end rejected");

    /* 5. Rejections: > 400 pairs, > 1 s total duration. */
    for (size_t i = 0; i < 401u; i++) {
        words[i] = rx_word(400, 500);
    }
    words[400] = amusant_rmt_word(400, false, 0u, true);
    CHECK(amusant_learnlong_decode(words, 401u, false, &dec) == AMUSANT_LEARNLONG_TOO_MANY_PAIRS, ">400 pairs rejected");

    for (size_t i = 0; i < 40u; i++) {
        words[i] = rx_word(20000u, 20000u); /* 40 * 40ms = 1.6s > 1s */
    }
    CHECK(amusant_learnlong_decode(words, 40u, false, &dec) == AMUSANT_LEARNLONG_TOO_LONG, ">1s duration rejected");

    /* 6. Rejections: repeat-only, wrong pair count (NEC 34 pairs, truncated 345 pairs). */
    words[0] = rx_word(9000, 2250);
    words[1] = amusant_rmt_word(560, false, 0u, true);
    CHECK(amusant_learnlong_decode(words, 2u, false, &dec) == AMUSANT_LEARNLONG_REPEAT_ONLY, "repeat-only rejected");

    n = build_ac344_rx(on_ref->bytes, words, 420, 3300, 1700, 400, 500, 1250, 400);
    CHECK(amusant_learnlong_decode(words, 34u, false, &dec) == AMUSANT_LEARNLONG_BAD_LENGTH, "34-pair length rejected");
    CHECK(amusant_learnlong_decode(words, 345u, false, &dec) == AMUSANT_LEARNLONG_BAD_LENGTH, "345-pair truncated rejected");

    /* 7. Rejections: bad header timing, bad bit mark/space timing, bad stop mark. */
    n = build_ac344_rx(on_ref->bytes, words, 420, 5000, 1700, 400, 500, 1250, 400);
    CHECK(amusant_learnlong_decode(words, n, false, &dec) == AMUSANT_LEARNLONG_BAD_HEADER, "bad header mark rejected");

    n = build_ac344_rx(on_ref->bytes, words, 420, 3300, 1700, 400, 500, 1250, 400);
    words[10] = rx_word(150, 500);
    CHECK(amusant_learnlong_decode(words, n, false, &dec) == AMUSANT_LEARNLONG_BAD_TIMING, "short bit mark rejected");

    n = build_ac344_rx(on_ref->bytes, words, 420, 3300, 1700, 400, 500, 1250, 400);
    words[10] = rx_word(400, 850); /* inside gap between zero_max (750) and one_min (950) */
    CHECK(amusant_learnlong_decode(words, n, false, &dec) == AMUSANT_LEARNLONG_BAD_TIMING, "ambiguous bit space rejected");

    n = build_ac344_rx(on_ref->bytes, words, 420, 3300, 1700, 400, 500, 1250, 900);
    CHECK(amusant_learnlong_decode(words, n, false, &dec) == AMUSANT_LEARNLONG_BAD_TIMING, "long stop mark rejected");

    /* 8. Rejections: bad fixed header bytes, bad inverse pairs (req 4.19 C1 / C4). */
    uint8_t bad[43];
    memcpy(bad, on_ref->bytes, 43u);
    bad[0] = 0x02u;
    n = build_ac344_rx(bad, words, 420, 3300, 1700, 400, 500, 1250, 400);
    CHECK(amusant_learnlong_decode(words, n, false, &dec) == AMUSANT_LEARNLONG_BAD_CHECK, "bad header byte rejected");

    const size_t bad_idx[] = {3u, 27u, 41u};
    for (size_t k = 0; k < sizeof(bad_idx) / sizeof(bad_idx[0]); k++) {
        memcpy(bad, on_ref->bytes, 43u);
        bad[bad_idx[k] + 1u] ^= 0x01u;
        n = build_ac344_rx(bad, words, 420, 3300, 1700, 400, 500, 1250, 400);
        CHECK(amusant_learnlong_decode(words, n, false, &dec) == AMUSANT_LEARNLONG_BAD_CHECK, "bad inverse pair rejected");
    }

    /* 9. validate_bytes edge cases: unsupported proto/carrier, bad length, >64 B, NULL. */
    CHECK(amusant_learnlong_validate_bytes(99u, on_ref->bytes, 43u) == AMUSANT_LEARNLONG_UNSUPPORTED_CARRIER, "unknown proto");
    CHECK(amusant_learnlong_validate_bytes(AMUSANT_LONG_PROTO_HITACHI_AC344, NULL, 43u) == AMUSANT_LEARNLONG_BAD_ARG, "NULL bytes");
    CHECK(amusant_learnlong_validate_bytes(AMUSANT_LONG_PROTO_HITACHI_AC344, on_ref->bytes, 65u) == AMUSANT_LEARNLONG_BAD_ARG, ">64 B");
    CHECK(amusant_learnlong_validate_bytes(AMUSANT_LONG_PROTO_HITACHI_AC344, on_ref->bytes, 42u) == AMUSANT_LEARNLONG_BAD_LENGTH, "42 B");
    CHECK(amusant_learnlong_validate_bytes(AMUSANT_LONG_PROTO_HITACHI_AC344, rf09, 43u) == AMUSANT_LEARNLONG_OK, "RF09 valid");

    /* 10. Shared TX encoder path: amusant_long_tx_run_bytes sends learned bytes with exact same ops. */
    fake_tx_t fx;
    memset(&fx, 0, sizeof(fx));
    amusant_long_tx_ops_t ops = {
        .set_carrier = f_carrier,
        .alloc = f_alloc,
        .release = f_release,
        .new_copy = f_new_copy,
        .new_bytes = f_new_bytes,
        .new_composite = f_new_comp,
        .transmit = f_tx,
        .wait = f_wait,
        .stop = f_stop,
        .del_encoder = f_del,
        .ctx = &fx,
    };
    CHECK(amusant_long_tx_run_bytes(&ops, AMUSANT_LONG_PROTO_HITACHI_AC344, rf09, 43u, 1500u) == AMUSANT_OK, "shared TX ok");
    CHECK(fx.carrier_hz == 38000u && fx.duty_pct == 50u, "shared TX carrier");
    CHECK(fx.transmitted_len == 43u && memcmp(fx.transmitted, rf09, 43u) == 0, "shared TX payload matches");
    CHECK(fx.calls_alloc == 1 && fx.calls_free == 1 && fx.calls_del == 1, "shared TX cleanup");

    /* Invalid proto / length rejected before any RMT call. */
    memset(&fx, 0, sizeof(fx));
    CHECK(amusant_long_tx_run_bytes(&ops, 99u, rf09, 43u, 1500u) == AMUSANT_INVALID, "shared TX unknown proto");
    CHECK(amusant_long_tx_run_bytes(&ops, AMUSANT_LONG_PROTO_HITACHI_AC344, rf09, 42u, 1500u) == AMUSANT_INVALID, "shared TX bad len");
    CHECK(fx.calls_carrier == 0 && fx.calls_alloc == 0 && fx.calls_transmit == 0, "no RMT call on invalid");

    /* Result names stay non-empty. */
    for (int r = 0; r < (int)AMUSANT_LEARNLONG_RESULT_COUNT_; r++) {
        const char *nm = amusant_learnlong_result_name((amusant_learnlong_result_t)r);
        CHECK(nm && nm[0] != '\0', "result name non-empty");
    }

    printf("amusant_ir_learn_long_test: %d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}

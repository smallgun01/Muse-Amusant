/*
 * Host tests for the built-in fixed long IR frames (amusant_ir_long.c) and their use by the IR service (amusant_ir.c).
 * Built with CONFIG_AMUSANT_IR_PRESETS (tests/v2/run_host_c_tests.py). Build and run: python tests/v2/run_host_c_tests.py
 *
 * Covers: the frame table and the reference check, the word sequence the composite encoder emits (346 mark/space pairs
 * per frame: header, 344 LSB-first bits, stop mark and 100 ms gap), carrier per protocol, the transmit runner with a
 * failure injected at every step (everything made is released, the driver is stopped before the payload copy is freed),
 * and amusant_ir_send for a long-frame reference (UNSUPPORTED without the port hook, no repeats, cleanup on every
 * failure). The Python test tests/v2/test_hitachi_ac344.py compares the same timeline with the generator's.
 * Nothing here touches hardware.
 */
#include "amusant_ir.h"
#include "amusant_ir_long.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if !CONFIG_AMUSANT_IR_PRESETS
#error "this test needs -DCONFIG_AMUSANT_IR_PRESETS=1 (run_host_c_tests.py adds it)"
#endif
static int g_failures;
static int g_checks;
#define CHECK(cond)                                                                  \
    do {                                                                             \
        g_checks++;                                                                  \
        if (!(cond)) {                                                               \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            g_failures++;                                                            \
        }                                                                            \
    } while (0)
/* ------------------------------------------------------------------ reference timeline from the words */
typedef struct {
    uint32_t mark, space;
} pair_t;
static size_t words_to_pairs(const uint32_t *w, size_t n, pair_t *out, size_t cap)
{
    size_t np = 0;
    for (size_t i = 0; i < n; i++) {
        uint32_t d0 = w[i] & 0x7FFFu, d1 = (w[i] >> 16) & 0x7FFFu;
        bool l0 = (w[i] >> 15) & 1u, l1 = (w[i] >> 31) & 1u;
        CHECK(d0 != 0 && d1 != 0); /* a zero duration would end the transmission early */
        if (l0) {
            CHECK(!l1 && np < cap);
            out[np].mark = d0;
            out[np].space = d1;
            np++;
        } else {
            CHECK(!l1 && np > 0);
            out[np - 1].space += d0 + d1; /* idle word: continues the gap */
        }
    }
    return np;
}
static void test_table(void)
{
    CHECK(amusant_long_count() == 2);
    for (size_t i = 0; i < amusant_long_count(); i++) {
        const amusant_long_frame_t *f = amusant_long_at(i);
        CHECK(f && f->bytes && amusant_long_proto(f->proto) && amusant_long_proto(f->proto)->payload_len == 43);
        uint16_t ref = (uint16_t)((uint16_t)f->proto << 8 | f->id);
        CHECK(amusant_long_find(ref) == f);
        amusant_nec_frame_t r = amusant_frame_make_long_ref(f->proto, f->id);
        CHECK(amusant_frame_is_long_ref(&r) && amusant_frame_holdable(&r) && !amusant_nec_frame_valid(&r) && r.address == ref);
    }
    CHECK(amusant_long_at(2) == NULL && amusant_long_find(0x0201) == NULL && amusant_long_find(0) == NULL);
    CHECK(amusant_long_find((uint16_t)(AMUSANT_LONG_PROTO_HITACHI_AC344 << 8 | 3)) == NULL);
    CHECK(amusant_long_proto(0) == NULL && amusant_long_proto(2) == NULL);
    /* Malformed references are not holdable. */
    amusant_nec_frame_t bad = amusant_frame_make_long_ref(AMUSANT_LONG_PROTO_HITACHI_AC344, 1);
    bad.command = 1;
    CHECK(!amusant_frame_holdable(&bad));
    bad = amusant_frame_make_long_ref(2, 1);
    CHECK(!amusant_frame_holdable(&bad));
    bad = amusant_frame_make_long_ref(AMUSANT_LONG_PROTO_HITACHI_AC344, 0);
    CHECK(!amusant_frame_holdable(&bad));
    bad = amusant_frame_make_long_ref(AMUSANT_LONG_PROTO_HITACHI_AC344, AMUSANT_LONG_ID_MAX + 1);
    CHECK(!amusant_frame_holdable(&bad));
    CHECK(!amusant_frame_holdable(NULL) && !amusant_frame_is_long_ref(NULL));
    /* A NEC frame is unchanged. */
    amusant_nec_frame_t nec = {.address = 0x24, .command = 0x16, .variant = AMUSANT_NEC_STANDARD};
    CHECK(amusant_frame_holdable(&nec) && !amusant_frame_is_long_ref(&nec));
    const amusant_long_proto_t *p = amusant_long_proto(AMUSANT_LONG_PROTO_HITACHI_AC344);
    CHECK(p->carrier_hz == 38000 && p->duty_pct == 50 && p->gap_us == 100000);
    /* The two frames differ only where the power flag lives (bytes 27, 28). */
    const uint8_t *on = amusant_long_find(0x0101)->bytes, *off = amusant_long_find(0x0102)->bytes;
    for (size_t i = 0; i < 43; i++) {
        CHECK((on[i] == off[i]) == (i != 27 && i != 28));
    }
}
static void test_timeline(void)
{
    for (size_t k = 0; k < amusant_long_count(); k++) {
        const amusant_long_frame_t *f = amusant_long_at(k);
        const amusant_long_proto_t *p = amusant_long_proto(f->proto);
        uint32_t words[AMUSANT_LONG_PAYLOAD_MAX * 8 + 8];
        size_t n = amusant_long_expand(f, words, sizeof(words) / sizeof(words[0]));
        CHECK(n == 1 + 344 + 3);
        CHECK(amusant_long_expand(f, words, n - 1) == 0 && amusant_long_expand(NULL, words, n) == 0);
        pair_t pr[400];
        size_t np = words_to_pairs(words, n, pr, 400);
        CHECK(np == 346);
        CHECK(pr[0].mark == 3300 && pr[0].space == 1700);
        for (unsigned i = 0; i < 344; i++) { /* bit order: byte 0 first, least significant bit first */
            unsigned bit = (f->bytes[i / 8] >> (i % 8)) & 1u;
            CHECK(pr[1 + i].mark == 400 && pr[1 + i].space == (bit ? 1250u : 500u));
        }
        CHECK(pr[345].mark == 400 && pr[345].space == 100000);
        /* The carrier lives with the protocol: 38 kHz at 50 % (NEC keeps its own setting in the ESP binding). */
        CHECK(p->carrier_hz == 38000 && p->duty_pct == 50);
        uint32_t total = 0;
        for (size_t i = 0; i < np; i++) {
            total += pr[i].mark + pr[i].space;
        }
        CHECK(total == 536500); /* generator: total_us 536500 */
    }
    /* One frame is far below the first-chunk limit of a single symbol word: stop words never hold a zero duration. */
    uint32_t sw[AMUSANT_LONG_STOP_WORDS_MAX];
    size_t ns = amusant_long_stop_words(amusant_long_proto(1), sw);
    CHECK(ns == 3);
}
/* ------------------------------------------------------------------ fake RMT ops with failure injection */
enum { S_CARRIER, S_ALLOC, S_COPY1, S_BYTES, S_COPY2, S_COMPOSITE, S_TRANSMIT, S_WAIT, S_COUNT };
typedef struct {
    int step;       /* 0.. : calls so far (per kind in fail_at) */
    int fail_kind;  /* which step fails; -1 none */
    int allocs, releases;
    int encs_made, encs_deleted;
    int copies;
    int stops;
    int composite_made;
    bool composite_live, sub_live[3];
    int carrier_hz, carrier_duty;
    uint32_t bit0, bit1;
    size_t payload_len;
    uint8_t payload_copy[AMUSANT_LONG_PAYLOAD_MAX];
    uint8_t *payload_ptr;
    int order[16], n_order;
    uint32_t wait_ms;
} fops_t;
static fops_t g_o;
static void note(int k)
{
    if (g_o.n_order < 16) {
        g_o.order[g_o.n_order++] = k;
    }
}
static amusant_status_t fo_carrier(void *c, uint32_t hz, uint8_t duty)
{
    (void)c;
    note(S_CARRIER);
    g_o.carrier_hz = (int)hz;
    g_o.carrier_duty = duty;
    return g_o.fail_kind == S_CARRIER ? AMUSANT_IO_ERROR : AMUSANT_OK;
}
static void *fo_alloc(void *c, size_t n)
{
    (void)c;
    note(S_ALLOC);
    if (g_o.fail_kind == S_ALLOC) {
        return NULL;
    }
    g_o.allocs++;
    g_o.payload_len = n;
    g_o.payload_ptr = calloc(1, n);
    return g_o.payload_ptr;
}
static void fo_release(void *c, void *p)
{
    (void)c;
    CHECK(p == g_o.payload_ptr);
    g_o.releases++;
    free(p);
}
static amusant_status_t fo_new_copy(void *c, void **enc)
{
    (void)c;
    int k = g_o.copies++ == 0 ? S_COPY1 : S_COPY2;
    note(k);
    if (g_o.fail_kind == k) {
        return AMUSANT_RESOURCE_LOW;
    }
    g_o.encs_made++;
    *enc = &g_o.sub_live[k == S_COPY1 ? 0 : 2];
    g_o.sub_live[k == S_COPY1 ? 0 : 2] = true;
    return AMUSANT_OK;
}
static amusant_status_t fo_new_bytes(void *c, uint32_t b0, uint32_t b1, void **enc)
{
    (void)c;
    note(S_BYTES);
    if (g_o.fail_kind == S_BYTES) {
        return AMUSANT_RESOURCE_LOW;
    }
    g_o.encs_made++;
    g_o.bit0 = b0;
    g_o.bit1 = b1;
    g_o.sub_live[1] = true;
    *enc = &g_o.sub_live[1];
    return AMUSANT_OK;
}
static amusant_status_t fo_new_composite(void *c, amusant_long_plan_t *plan, void **enc)
{
    (void)c;
    note(S_COMPOSITE);
    if (g_o.fail_kind == S_COMPOSITE) {
        return AMUSANT_RESOURCE_LOW; /* the sub-encoders stay with the caller */
    }
    CHECK(plan->hdr_enc && plan->bytes_enc && plan->stop_enc && plan->payload && plan->len == 43 && plan->n_stop == 3);
    g_o.encs_made++;
    g_o.composite_live = true;
    *enc = &g_o.composite_made;
    return AMUSANT_OK;
}
static amusant_status_t fo_transmit(void *c, void *enc, const uint8_t *payload, size_t len)
{
    (void)c;
    note(S_TRANSMIT);
    CHECK(enc == &g_o.composite_made && payload == g_o.payload_ptr && len == 43);
    memcpy(g_o.payload_copy, payload, len);
    return g_o.fail_kind == S_TRANSMIT ? AMUSANT_IO_ERROR : AMUSANT_OK;
}
static amusant_status_t fo_wait(void *c, uint32_t ms)
{
    (void)c;
    note(S_WAIT);
    g_o.wait_ms = ms;
    return g_o.fail_kind == S_WAIT ? AMUSANT_TIMEOUT : AMUSANT_OK;
}
static void fo_stop(void *c)
{
    (void)c;
    g_o.stops++;
}
static void fo_del(void *c, void *enc)
{
    (void)c;
    g_o.encs_deleted++;
    if (enc == &g_o.composite_made) {
        CHECK(g_o.composite_live);
        g_o.composite_live = false;
        for (int i = 0; i < 3; i++) { /* the composite owns and deletes the three */
            g_o.sub_live[i] = false;
        }
    } else {
        for (int i = 0; i < 3; i++) {
            if (enc == &g_o.sub_live[i]) {
                CHECK(g_o.sub_live[i]);
                g_o.sub_live[i] = false;
            }
        }
    }
}
static const amusant_long_tx_ops_t k_fo = {fo_carrier, fo_alloc,   fo_release, fo_new_copy, fo_new_bytes,
                                           fo_new_composite, fo_transmit, fo_wait,    fo_stop,     fo_del,      NULL};
static amusant_status_t run_with(int fail_kind, uint16_t ref)
{
    memset(&g_o, 0, sizeof(g_o));
    g_o.fail_kind = fail_kind;
    return amusant_long_tx_run(&k_fo, ref, AMUSANT_IR_TX_LONG_TIMEOUT_MS);
}
static void test_runner(void)
{
    const amusant_long_frame_t *f = amusant_long_find(0x0101);
    CHECK(run_with(-1, 0x0101) == AMUSANT_OK);
    CHECK(g_o.n_order == 8);
    for (int i = 0; i < 8; i++) {
        CHECK(g_o.order[i] == i); /* carrier, alloc, copy, bytes, copy, composite, transmit, wait */
    }
    CHECK(g_o.carrier_hz == 38000 && g_o.carrier_duty == 50);
    CHECK(g_o.payload_len == 43 && !memcmp(g_o.payload_copy, f->bytes, 43));
    CHECK(g_o.wait_ms == AMUSANT_IR_TX_LONG_TIMEOUT_MS && g_o.stops == 0);
    CHECK(g_o.allocs == 1 && g_o.releases == 1 && !g_o.composite_live && !g_o.sub_live[0] && !g_o.sub_live[1] && !g_o.sub_live[2]);
    CHECK(g_o.bit0 == amusant_rmt_word(400, true, 500, false) && g_o.bit1 == amusant_rmt_word(400, true, 1250, false));
    /* Failure at every step: a failed step releases exactly what the earlier steps made; the driver is stopped when
     * a transmission may be running; the status says what failed. */
    static const amusant_status_t want[S_COUNT] = {AMUSANT_IO_ERROR, AMUSANT_RESOURCE_LOW, AMUSANT_RESOURCE_LOW,
                                                   AMUSANT_RESOURCE_LOW, AMUSANT_RESOURCE_LOW, AMUSANT_RESOURCE_LOW,
                                                   AMUSANT_IO_ERROR, AMUSANT_TIMEOUT};
    for (int k = 0; k < S_COUNT; k++) {
        CHECK(run_with(k, 0x0102) == want[k]);
        CHECK(g_o.allocs == g_o.releases);
        CHECK(!g_o.composite_live && !g_o.sub_live[0] && !g_o.sub_live[1] && !g_o.sub_live[2]);
        CHECK(g_o.stops == (k >= S_TRANSMIT ? 1 : 0));
        CHECK(g_o.n_order == k + 1);
    }
    /* Unknown reference: nothing is called. */
    CHECK(run_with(-1, 0x0103) == AMUSANT_INVALID && g_o.n_order == 0);
    CHECK(run_with(-1, 0) == AMUSANT_INVALID && g_o.n_order == 0);
    CHECK(amusant_long_tx_run(NULL, 0x0101, 1000) == AMUSANT_INVALID);
}
/* ------------------------------------------------------------------ amusant_ir_send with a long-frame reference */
typedef struct {
    int rail_claims, rail_releases, tx_opens, tx_closes, tx_sends, tx_long_calls, audio_ends;
    uint16_t last_ref;
    uint32_t last_timeout;
    amusant_status_t open_st, long_st;
    bool rail_on;
} hw_t;
static hw_t g_h;
static amusant_status_t h_claim(void *c)
{
    (void)c;
    g_h.rail_claims++;
    g_h.rail_on = true;
    return AMUSANT_OK;
}
static amusant_status_t h_release(void *c)
{
    (void)c;
    g_h.rail_releases++;
    g_h.rail_on = false;
    return AMUSANT_OK;
}
static amusant_status_t h_audio_begin(void *c, uint32_t *e)
{
    (void)c;
    *e = 1;
    return AMUSANT_OK;
}
static void h_audio_end(void *c)
{
    (void)c;
    g_h.audio_ends++;
}
static bool h_preempted(void *c, uint32_t e)
{
    (void)c;
    (void)e;
    return false;
}
static amusant_status_t h_rx_open(void *c)
{
    (void)c;
    return AMUSANT_UNAVAILABLE;
}
static amusant_status_t h_rx_arm(void *c)
{
    (void)c;
    return AMUSANT_UNAVAILABLE;
}
static amusant_status_t h_rx_take(void *c, const uint32_t **w, size_t *n)
{
    (void)c;
    (void)w;
    (void)n;
    return AMUSANT_UNAVAILABLE;
}
static void h_rx_close(void *c)
{
    (void)c;
}
static amusant_status_t h_tx_open(void *c)
{
    (void)c;
    g_h.tx_opens++;
    return g_h.open_st;
}
static amusant_status_t h_tx_send(void *c, const uint32_t *w, size_t n, uint32_t t)
{
    (void)c;
    (void)w;
    (void)n;
    (void)t;
    g_h.tx_sends++;
    return AMUSANT_OK;
}
static void h_tx_close(void *c)
{
    (void)c;
    g_h.tx_closes++;
}
static uint32_t h_now(void *c)
{
    (void)c;
    return 0;
}
static amusant_status_t h_tx_long(void *c, uint16_t ref, uint32_t t)
{
    (void)c;
    g_h.tx_long_calls++;
    g_h.last_ref = ref;
    g_h.last_timeout = t;
    return g_h.long_st;
}
static bool h_known(void *c, uint16_t ref)
{
    (void)c;
    return amusant_long_find(ref) != NULL; /* as the ESP binding: the built-in table */
}
static int g_lock_calls; /* every lease reservation or release takes the lease lock: 0 = the lease manager was not touched */
static bool lk(void *c)
{
    (void)c;
    g_lock_calls++;
    return true;
}
static void ulk(void *c)
{
    (void)c;
}
static amusant_lease_mgr_t g_leases;
static amusant_ir_t g_ir;
static void ir_setup(bool with_long)
{
    memset(&g_h, 0, sizeof(g_h));
    g_lock_calls = 0;
    g_h.open_st = AMUSANT_OK;
    g_h.long_st = AMUSANT_OK;
    amusant_ir_port_t port = {h_claim, h_release, h_audio_begin, h_audio_end, h_preempted, h_rx_open, h_rx_arm,
                              h_rx_take, h_rx_close, h_tx_open, h_tx_send, h_tx_close, h_now, NULL, NULL, NULL, NULL, NULL};
    if (with_long) {
        port.tx_send_long = h_tx_long;
        port.tx_long_known = h_known;
    }
    amusant_lease_init(&g_leases, (amusant_lock_port_t){lk, ulk, NULL});
    amusant_ir_init(&g_ir, &port, &g_leases, (amusant_ir_policy_t){true, true, false});
}
static void test_ir_send_long(void)
{
    amusant_nec_frame_t r = amusant_frame_make_long_ref(AMUSANT_LONG_PROTO_HITACHI_AC344, 2);
    ir_setup(true);
    CHECK(amusant_ir_send(&g_ir, &r, 0) == AMUSANT_SENT);
    CHECK(g_h.tx_long_calls == 1 && g_h.tx_sends == 0 && g_h.last_ref == r.address);
    CHECK(g_h.last_timeout == AMUSANT_IR_TX_LONG_TIMEOUT_MS && g_h.last_timeout >= 1000 && g_h.last_timeout <= 2000);
    CHECK(g_h.rail_claims == 1 && g_h.rail_releases == 1 && g_h.tx_opens == 1 && g_h.tx_closes == 1 && !g_h.rail_on);
    CHECK(amusant_ir_state(&g_ir) == AMUSANT_IR_OFF && !amusant_ir_release_pending(&g_ir) && g_ir.stats.sent == 1);
    /* A long frame is sent once: repeats are refused before any port call. */
    int claims = g_h.rail_claims;
    CHECK(amusant_ir_send(&g_ir, &r, 1) == AMUSANT_INVALID && g_h.rail_claims == claims);
    /* A malformed reference is refused before any port call. */
    amusant_nec_frame_t bad = r;
    bad.command = 5;
    CHECK(amusant_ir_send(&g_ir, &bad, 0) == AMUSANT_INVALID && g_h.rail_claims == claims);
    /* Driver failure and timeout: reported, rail released, nothing retried. */
    g_h.long_st = AMUSANT_TIMEOUT;
    CHECK(amusant_ir_send(&g_ir, &r, 0) == AMUSANT_TIMEOUT && g_h.tx_long_calls == 2);
    CHECK(g_h.rail_releases == g_h.rail_claims && g_h.tx_closes == g_h.tx_opens && !g_h.rail_on);
    g_h.long_st = AMUSANT_IO_ERROR;
    CHECK(amusant_ir_send(&g_ir, &r, 0) == AMUSANT_IO_ERROR && g_h.tx_long_calls == 3);
    CHECK(g_h.rail_releases == g_h.rail_claims && g_h.tx_closes == g_h.tx_opens && !g_h.rail_on && g_ir.stats.send_failed == 2);
    /* tx_open failure: the long hook is never called. */
    g_h.open_st = AMUSANT_RESOURCE_LOW;
    CHECK(amusant_ir_send(&g_ir, &r, 0) == AMUSANT_RESOURCE_LOW && g_h.tx_long_calls == 3);
    CHECK(g_h.rail_releases == g_h.rail_claims && !g_h.rail_on && amusant_ir_state(&g_ir) == AMUSANT_IR_OFF);
    g_h.open_st = AMUSANT_OK;
    g_h.long_st = AMUSANT_OK;
    CHECK(amusant_ir_send(&g_ir, &r, 0) == AMUSANT_SENT); /* the service recovered */
    /* An image without the hook (every variant but BetaRail): UNSUPPORTED before any port call. */
    ir_setup(false);
    CHECK(amusant_ir_send(&g_ir, &r, 0) == AMUSANT_UNSUPPORTED);
    CHECK(g_h.rail_claims == 0 && g_h.tx_opens == 0 && g_h.tx_long_calls == 0);
    /* NEC frames still go through tx_send, with the NEC limits. */
    ir_setup(true);
    amusant_nec_frame_t nec = {.address = 0x24, .command = 0x16, .variant = AMUSANT_NEC_STANDARD};
    CHECK(amusant_ir_send(&g_ir, &nec, 0) == AMUSANT_SENT && g_h.tx_sends == 1 && g_h.tx_long_calls == 0);
    CHECK(amusant_ir_send(&g_ir, &nec, AMUSANT_NEC_MAX_REPEATS + 1) == AMUSANT_INVALID);
}
/* Council R1-1: a long-frame reference is validated BEFORE any lease or rail claim. Phantom references (ids 3..8 are
 * well-formed but not in the built-in table, e.g. from a newer firmware's store) and every reference on an image without
 * the encoder answer UNSUPPORTED with no lease, rail, TX open or port call; never INVALID after a claim. */
static void test_ir_send_unknown_ref(void)
{
    ir_setup(true);
    for (uint8_t id = 3; id <= AMUSANT_LONG_ID_MAX; id++) {
        amusant_nec_frame_t ph = amusant_frame_make_long_ref(AMUSANT_LONG_PROTO_HITACHI_AC344, id);
        CHECK(amusant_frame_is_long_ref(&ph) && amusant_long_find(ph.address) == NULL);
        CHECK(amusant_ir_send(&g_ir, &ph, 0) == AMUSANT_UNSUPPORTED);
        CHECK(amusant_ir_send(&g_ir, &ph, 1) == AMUSANT_UNSUPPORTED); /* still UNSUPPORTED, not INVALID */
    }
    CHECK(g_lock_calls == 0 && g_leases.held == 0 && g_leases.denied == 0);
    CHECK(g_h.rail_claims == 0 && g_h.rail_releases == 0 && g_h.tx_opens == 0 && g_h.tx_closes == 0);
    CHECK(g_h.tx_long_calls == 0 && g_h.tx_sends == 0 && g_h.audio_ends == 0);
    CHECK(g_ir.stats.sent == 0 && g_ir.stats.send_failed == 0 && amusant_ir_state(&g_ir) == AMUSANT_IR_OFF);
    /* An image without the encoder: every long reference, known or not, is UNSUPPORTED up front (repeats too). */
    ir_setup(false);
    for (uint8_t id = 1; id <= AMUSANT_LONG_ID_MAX; id++) {
        amusant_nec_frame_t r = amusant_frame_make_long_ref(AMUSANT_LONG_PROTO_HITACHI_AC344, id);
        CHECK(amusant_ir_send(&g_ir, &r, 0) == AMUSANT_UNSUPPORTED && amusant_ir_send(&g_ir, &r, 1) == AMUSANT_UNSUPPORTED);
    }
    CHECK(g_lock_calls == 0 && g_h.rail_claims == 0 && g_h.tx_opens == 0 && g_h.tx_long_calls == 0);
    /* A valid built-in reference still sends, and then really claims and releases. */
    ir_setup(true);
    amusant_nec_frame_t on = amusant_frame_make_long_ref(AMUSANT_LONG_PROTO_HITACHI_AC344, 1);
    CHECK(amusant_ir_send(&g_ir, &on, 0) == AMUSANT_SENT && g_lock_calls > 0);
    CHECK(g_h.rail_claims == 1 && g_h.rail_releases == 1 && g_h.tx_long_calls == 1 && g_h.last_ref == on.address && g_leases.held == 0);
}
int main(void)
{
    test_table();
    test_timeline();
    test_runner();
    test_ir_send_long();
    test_ir_send_unknown_ref();
    printf("amusant_long_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}

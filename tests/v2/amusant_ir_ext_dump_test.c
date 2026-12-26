/*
 * Host tests for the capture-only raw IR timing dump on the external receiver (G10, AMUSANT_IR_EXT_DUMP =
 * CONFIG_AMUSANT_IR_RAW_DUMP && CONFIG_AMUSANT_IR_EXT_RX; task 24 go/no-go, design.md 11.7).
 * Build and run: python tests/v2/run_host_c_tests.py (compiled with -DCONFIG_AMUSANT_IR_RAW_DUMP=1 -DCONFIG_AMUSANT_IR_EXT_RX=1).
 *
 * Verifies:
 *   - No EXT_5V rail claim or RAIL_5V lease; speaker-amp exclusion is kept.
 *   - An AC344-sized capture (346 pairs, fits inside AMUSANT_IR_DUMP_RX_WORDS = 512) is stashed, re-armed, and emitted in full.
 *   - Cancel, preemption, open failure, and missing hook all clean up GPIO10 and leases cleanly.
 *   - Broker admits AMUSANT_ACT_IR_DUMP_EXT for AMUSANT_SRC_BENCH only (denies Muse, UI, rule) and validates duration bounds.
 */
#include "amusant_broker.h"
#include "amusant_ir.h"
#include "amusant_ir_dump.h"
#include "amusant_ir_ext_rx.h"
#include "amusant_lease.h"
#include "amusant_nec.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#if !AMUSANT_IR_EXT_DUMP
#error "this test requires CONFIG_AMUSANT_IR_RAW_DUMP && CONFIG_AMUSANT_IR_EXT_RX"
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

typedef struct {
    uint32_t now;
    int rail_claims, rail_releases;
    int audio_begins, audio_ends;
    int rx_open_builtin, rx_open_ext_dump, rx_arms, rx_closes;
    int stash_calls, emit_calls;
    size_t last_n;
    uint32_t last_seq;
    uint32_t leases_at_open;
    bool fail_audio, fail_open, fail_arm, preempted;
    bool have_cap;
    uint32_t cap[AMUSANT_IR_DUMP_RX_WORDS];
    size_t cap_n;
    uint32_t order[16];
    int n_order;
    amusant_ir_ext_rx_t ext;
    int g10_opens, g10_closes, g10_releases, pin_violations;
    amusant_lease_mgr_t *leases;
} hw_t;

static amusant_status_t g_open(void *c, int gpio)
{
    hw_t *h = c;
    if (gpio != AMUSANT_GROVE_G10_GPIO) {
        h->pin_violations++;
    }
    h->g10_opens++;
    return AMUSANT_OK;
}
static void g_close(void *c, int gpio)
{
    hw_t *h = c;
    if (gpio != AMUSANT_GROVE_G10_GPIO) {
        h->pin_violations++;
    }
    h->g10_closes++;
}
static void g_release(void *c, int gpio)
{
    hw_t *h = c;
    if (gpio != AMUSANT_GROVE_G10_GPIO) {
        h->pin_violations++;
    }
    h->g10_releases++;
}

static amusant_status_t f_rail_claim(void *c)
{
    ((hw_t *)c)->rail_claims++;
    return AMUSANT_OK;
}
static amusant_status_t f_rail_release(void *c)
{
    ((hw_t *)c)->rail_releases++;
    return AMUSANT_OK;
}
static amusant_status_t f_audio_begin(void *c, uint32_t *ep)
{
    hw_t *h = c;
    *ep = 1;
    if (h->fail_audio) {
        return AMUSANT_BUSY;
    }
    h->audio_begins++;
    return AMUSANT_OK;
}
static void f_audio_end(void *c)
{
    ((hw_t *)c)->audio_ends++;
}
static bool f_preempted(void *c, uint32_t ep)
{
    (void)ep;
    return ((hw_t *)c)->preempted;
}
static amusant_status_t f_rx_open_builtin(void *c)
{
    ((hw_t *)c)->rx_open_builtin++;
    return AMUSANT_OK;
}
static amusant_status_t f_rx_open_ext_dump(void *c)
{
    hw_t *h = c;
    h->rx_open_ext_dump++;
    h->leases_at_open = amusant_lease_held(h->leases);
    if (h->fail_open) {
        return AMUSANT_RESOURCE_LOW;
    }
    amusant_ir_ext_rx_port_t pp = {g_open, g_close, g_release, h};
    return amusant_ir_ext_rx_open(&h->ext, &pp);
}
static amusant_status_t f_rx_arm(void *c)
{
    hw_t *h = c;
    if (h->n_order < 16) {
        h->order[h->n_order++] = 2; /* arm */
    }
    h->rx_arms++;
    return h->fail_arm ? AMUSANT_IO_ERROR : AMUSANT_OK;
}
static amusant_status_t f_rx_take(void *c, const uint32_t **w, size_t *n)
{
    hw_t *h = c;
    if (!h->have_cap) {
        return AMUSANT_PENDING;
    }
    h->have_cap = false;
    *w = h->cap;
    *n = h->cap_n;
    return AMUSANT_OK;
}
static void f_rx_close(void *c)
{
    hw_t *h = c;
    h->rx_closes++;
    amusant_ir_ext_rx_port_t pp = {g_open, g_close, g_release, h};
    amusant_ir_ext_rx_close(&h->ext, &pp);
}
static bool f_stash(void *c, const uint32_t *w, size_t n, uint32_t t_ms)
{
    (void)w, (void)t_ms;
    hw_t *h = c;
    if (h->n_order < 16) {
        h->order[h->n_order++] = 1; /* stash */
    }
    h->stash_calls++;
    h->last_n = n;
    return true;
}
static void f_emit(void *c, uint32_t seq)
{
    hw_t *h = c;
    if (h->n_order < 16) {
        h->order[h->n_order++] = 3; /* emit */
    }
    h->emit_calls++;
    h->last_seq = seq;
}
static uint32_t f_now(void *c)
{
    return ((hw_t *)c)->now;
}
static bool lk_lock(void *c)
{
    (void)c;
    return true;
}
static void lk_unlock(void *c)
{
    (void)c;
}

typedef struct {
    hw_t hw;
    amusant_lease_mgr_t leases;
    amusant_ir_t ir;
    amusant_broker_t broker;
} rig_t;

static void rig_init(rig_t *r, bool set_dump_port)
{
    memset(r, 0, sizeof(*r));
    r->hw.leases = &r->leases;
    amusant_lease_init(&r->leases, (amusant_lock_port_t){lk_lock, lk_unlock, NULL});
    amusant_ir_port_t p = {
        .rail_claim = f_rail_claim, .rail_release = f_rail_release,
        .audio_excl_begin = f_audio_begin, .audio_excl_end = f_audio_end, .audio_preempted = f_preempted,
        .rx_open = f_rx_open_builtin, .rx_arm = f_rx_arm, .rx_take = f_rx_take, .rx_close = f_rx_close,
        .now_ms = f_now, .ctx = &r->hw,
    };
    amusant_ir_init(&r->ir, &p, &r->leases, (amusant_ir_policy_t){.enabled = true, .rail_allowed = true, .rx_mark_level = false});
    if (set_dump_port) {
        amusant_ir_dump_port_t dp = {.rx_open_ext_dump = f_rx_open_ext_dump, .dump_stash = f_stash, .dump_emit = f_emit};
        amusant_ir_set_dump_port(&r->ir, &dp);
    }
}

static void assert_clean(rig_t *r)
{
    CHECK(amusant_ir_state(&r->ir) == AMUSANT_IR_OFF);
    CHECK(amusant_lease_held(&r->leases) == 0);
    CHECK(r->hw.rail_claims == 0 && r->hw.rail_releases == 0);
    CHECK(r->hw.rx_open_builtin == 0);
    CHECK(r->hw.audio_begins == r->hw.audio_ends);
    CHECK(r->hw.g10_opens == r->hw.g10_releases);
    CHECK(r->hw.pin_violations == 0);
}

static void test_ext_dump_ac344_no_rail_and_order(void)
{
    rig_t r;
    rig_init(&r, true);
    CHECK(amusant_ir_ext_dump_begin(&r.ir, 5000) == AMUSANT_PENDING);
    CHECK(r.hw.leases_at_open == (AMUSANT_LEASE_IR_RX | AMUSANT_LEASE_AUDIO_EXCL));
    CHECK(r.hw.rail_claims == 0 && r.hw.audio_begins == 1 && r.hw.rx_open_ext_dump == 1 && r.hw.g10_opens == 1);
    /* AC344-sized capture: 346 pairs (header + 344 bits + stop) */
    for (size_t i = 0; i < 346; i++) {
        r.hw.cap[i] = amusant_rmt_word(400, false, (i == 345) ? 0 : 500, true);
    }
    r.hw.cap_n = 346;
    r.hw.have_cap = true;
    amusant_ir_learn_result_t res;
    CHECK(amusant_ir_learn_poll(&r.ir, &res) == AMUSANT_PENDING);
    CHECK(r.hw.stash_calls == 1 && r.hw.last_n == 346 && r.hw.emit_calls == 1 && r.hw.last_seq == 1);
    /* order: initial arm(2), stash(1), re-arm(2), emit(3) */
    CHECK(r.hw.n_order == 4 && r.hw.order[0] == 2 && r.hw.order[1] == 1 && r.hw.order[2] == 2 && r.hw.order[3] == 3);
    r.hw.now = 5000;
    CHECK(amusant_ir_learn_poll(&r.ir, &res) == AMUSANT_OK);
    CHECK(res.dump_captures == 1 && res.dump_dropped == 0 && res.dump_reason == AMUSANT_IR_DUMP_END_TIME);
    assert_clean(&r);
}

static void test_ext_dump_errors_and_cleanup(void)
{
    rig_t r;
    rig_init(&r, false);
    CHECK(amusant_ir_ext_dump_begin(&r.ir, 5000) == AMUSANT_UNSUPPORTED);
    assert_clean(&r);

    rig_init(&r, true);
    CHECK(amusant_ir_ext_dump_begin(&r.ir, 4999) == AMUSANT_INVALID);
    CHECK(amusant_ir_ext_dump_begin(&r.ir, 60001) == AMUSANT_INVALID);
    r.hw.fail_audio = true;
    CHECK(amusant_ir_ext_dump_begin(&r.ir, 5000) == AMUSANT_BUSY);
    assert_clean(&r);
    r.hw.fail_audio = false;

    r.hw.fail_open = true;
    CHECK(amusant_ir_ext_dump_begin(&r.ir, 5000) == AMUSANT_RESOURCE_LOW);
    assert_clean(&r);
    r.hw.fail_open = false;

    r.hw.fail_arm = true;
    CHECK(amusant_ir_ext_dump_begin(&r.ir, 5000) == AMUSANT_IO_ERROR);
    assert_clean(&r);
    r.hw.fail_arm = false;

    /* cancel */
    amusant_ir_learn_result_t res;
    CHECK(amusant_ir_ext_dump_begin(&r.ir, 10000) == AMUSANT_PENDING);
    amusant_ir_cancel(&r.ir);
    CHECK(amusant_ir_learn_poll(&r.ir, &res) == AMUSANT_CANCELLED && res.dump_reason == AMUSANT_IR_DUMP_END_CANCELLED);
    assert_clean(&r);

    /* audio preemption */
    CHECK(amusant_ir_ext_dump_begin(&r.ir, 10000) == AMUSANT_PENDING);
    r.hw.preempted = true;
    CHECK(amusant_ir_learn_poll(&r.ir, &res) == AMUSANT_PREEMPTED && res.dump_reason == AMUSANT_IR_DUMP_END_PREEMPTED);
    assert_clean(&r);
}

static int g_replies;
static amusant_reply_t g_last;
static void on_reply(void *ctx, const amusant_reply_t *rep)
{
    (void)ctx;
    g_replies++;
    g_last = *rep;
}

static void test_broker_admits_ext_dump_for_bench_only(void)
{
    rig_t r;
    rig_init(&r, true);
    amusant_broker_init(&r.broker, (amusant_lock_port_t){lk_lock, lk_unlock, NULL}, &r.ir,
                        (amusant_record_port_t){NULL, NULL}, (amusant_broker_policy_t){.remote_enabled = true});
    amusant_request_t q;
    memset(&q, 0, sizeof(q));
    q.id = 1;
    q.kind = AMUSANT_ACT_IR_DUMP_EXT;
    q.arg.learn.timeout_ms = 5000;
    q.expires_ms = 10000;
    q.done = on_reply;
    const amusant_source_t denied[] = {AMUSANT_SRC_MUSE, AMUSANT_SRC_LOCAL_UI, AMUSANT_SRC_LOCAL_RULE};
    for (size_t i = 0; i < sizeof(denied) / sizeof(denied[0]); i++) {
        q.source = denied[i];
        q.session_gen = r.broker.session_gen;
        CHECK(amusant_broker_submit(&r.broker, &q) == AMUSANT_DENIED);
    }
    q.source = AMUSANT_SRC_BENCH;
    q.arg.learn.timeout_ms = 1000;
    CHECK(amusant_broker_submit(&r.broker, &q) == AMUSANT_INVALID);
    q.arg.learn.timeout_ms = 5000;
    g_replies = 0;
    CHECK(amusant_broker_submit(&r.broker, &q) == AMUSANT_PENDING);
    uint32_t wait = 0;
    CHECK(amusant_broker_step(&r.broker, &wait) && g_replies == 0 && r.hw.rail_claims == 0 && r.hw.g10_opens == 1);
    r.hw.now = 5000;
    CHECK(!amusant_broker_step(&r.broker, &wait) && g_replies == 1);
    CHECK(g_last.kind == AMUSANT_ACT_IR_DUMP_EXT && g_last.status == AMUSANT_OK);
    assert_clean(&r);
}

int main(void)
{
    test_ext_dump_ac344_no_rail_and_order();
    test_ext_dump_errors_and_cleanup();
    test_broker_admits_ext_dump_for_bench_only();
    printf("amusant_ir_ext_dump_test: %d checks, %d failure(s)\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}

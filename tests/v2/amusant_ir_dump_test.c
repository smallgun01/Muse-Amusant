/*
 * Host tests for the raw IR timing dump (CONFIG_AMUSANT_IR_RAW_DUMP, docs/v2/ir-raw-dump.md): the chunk formatter
 * (amusant_ir_dump.c), the dump session in the IR service (amusant_ir.c) and its broker action (amusant_broker.c).
 * Build and run: python tests/v2/run_host_c_tests.py (this test is compiled with -DCONFIG_AMUSANT_IR_RAW_DUMP=1).
 *
 * The code under test is the real code; only the hardware port is a fake that counts every call, records the order of
 * arm / stash / emit and can fail any step. Nothing here touches hardware.
 */
#include "amusant_broker.h"
#include "amusant_ir.h"
#include "amusant_ir_dump.h"
#include "amusant_lease.h"
#include "amusant_nec.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

/* ------------------------------------------------------------------ formatter */

typedef struct {
    char lines[16][AMUSANT_IR_DUMP_LINE_MAX];
    int n;
} sink_t;
static void sink_write(void *ctx, const char *line)
{
    sink_t *s = ctx;
    if (s->n < 16) {
        snprintf(s->lines[s->n], sizeof(s->lines[0]), "%s", line);
    }
    s->n++;
}

static void test_emit_chunks_every_capture_in_full(void)
{
    uint32_t w[100];
    for (unsigned i = 0; i < 100; i++) {
        w[i] = amusant_rmt_word(80 + i, false, 1000 + i, true);
    }
    char buf[AMUSANT_IR_DUMP_LINE_MAX];
    sink_t s = {.n = 0};
    size_t parts = amusant_ir_dump_emit(7, 1234, w, 100, buf, sizeof(buf), sink_write, &s);
    CHECK(parts == 6 && s.n == 6); /* 200 entries, 36 per chunk */
    unsigned total = 0;
    for (int k = 0; k < s.n; k++) {
        size_t len = strlen(s.lines[k]);
        CHECK(len > 0 && len <= 400 && s.lines[k][len - 1] == '\n');
        char head[64];
        snprintf(head, sizeof(head), "@amusant.ir.raw seq=7 part=%d/6 t_ms=1234 n=100 [", k + 1);
        CHECK(strncmp(s.lines[k], head, strlen(head)) == 0);
        for (const char *p = s.lines[k] + strlen(head); *p && *p != ']'; p++) {
            total += (*p == ':');
        }
    }
    CHECK(total == 200);
    CHECK(strstr(s.lines[0], "[0:80,1:1000,0:81,1:1001,") != NULL); /* level:duration, in capture order */
    CHECK(strstr(s.lines[5], "0:179,1:1099]") != NULL);             /* the last entry is in the last chunk */
}

static void test_emit_edges(void)
{
    char buf[AMUSANT_IR_DUMP_LINE_MAX];
    sink_t s = {.n = 0};
    uint32_t w[3] = {amusant_rmt_word(100, false, 200, true), amusant_rmt_word(300, false, 0, true),
                     amusant_rmt_word(999, false, 999, true)}; /* zero duration ends the capture */
    CHECK(amusant_ir_dump_emit(1, 0, w, 3, buf, sizeof(buf), sink_write, &s) == 1);
    CHECK(strstr(s.lines[0], "n=3 [0:100,1:200,0:300]\n") != NULL);
    s.n = 0;
    CHECK(amusant_ir_dump_emit(2, 5, w, 0, buf, sizeof(buf), sink_write, &s) == 1 && strstr(s.lines[0], "n=0 []\n"));
    CHECK(amusant_ir_dump_emit(2, 5, w, 3, buf, 100, sink_write, &s) == 0); /* too small a buffer: nothing printed */
    /* a full-size capture stays bounded: 512 symbols, 15 chunks, every line within the buffer */
    static uint32_t big[AMUSANT_IR_DUMP_RX_WORDS];
    for (unsigned i = 0; i < AMUSANT_IR_DUMP_RX_WORDS; i++) {
        big[i] = amusant_rmt_word(32767, true, 32767, true);
    }
    sink_t s2 = {.n = 0};
    CHECK(amusant_ir_dump_emit(80, 4294967295u, big, AMUSANT_IR_DUMP_RX_WORDS, buf, sizeof(buf), sink_write, &s2) == 29);
    for (int k = 0; k < 16; k++) {
        CHECK(strlen(s2.lines[k]) < 400);
    }
    char end[96];
    CHECK(amusant_ir_dump_format_end(end, sizeof(end), 12, 3, AMUSANT_IR_DUMP_END_MAX) > 0);
    CHECK(strcmp(end, "@amusant.ir.raw end captures=12 dropped=3 reason=max\n") == 0);
    CHECK(amusant_ir_dump_format_end(end, 10, 1, 1, AMUSANT_IR_DUMP_END_TIME) == -1);
}

/* ------------------------------------------------------------------ fake port */

typedef struct {
    uint32_t now;
    int rail_claims, rail_releases, audio_begins, audio_ends, opens, dump_opens, closes, arms, stashes, emits;
    bool fail_audio, fail_rail, fail_open, fail_stash, deny_release_once, armed, deliver, preempted;
    int fail_arm_at; /* the Nth arm fails (1-based; 0: never) */
    bool rail_on;
    size_t cur_n;
    uint32_t cur[AMUSANT_IR_DUMP_RX_WORDS];
    uint32_t stash_t[200];
    uint32_t emit_seq[200];
    char log[512];
    size_t log_n;
} hw_t;
static void note(hw_t *h, char c)
{
    if (h->log_n + 1 < sizeof(h->log)) {
        h->log[h->log_n++] = c;
        h->log[h->log_n] = '\0';
    }
}
static amusant_status_t f_rail_claim(void *c)
{
    hw_t *h = c;
    if (h->fail_rail) {
        return AMUSANT_UNAVAILABLE;
    }
    h->rail_claims++;
    h->rail_on = true;
    return AMUSANT_OK;
}
static amusant_status_t f_rail_release(void *c)
{
    hw_t *h = c;
    if (h->deny_release_once) {
        h->deny_release_once = false;
        return AMUSANT_IO_ERROR;
    }
    h->rail_releases++;
    h->rail_on = false;
    return AMUSANT_OK;
}
static amusant_status_t f_audio_begin(void *c, uint32_t *epoch)
{
    hw_t *h = c;
    *epoch = 1;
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
static bool f_preempted(void *c, uint32_t epoch)
{
    (void)epoch;
    return ((hw_t *)c)->preempted;
}
static amusant_status_t f_open(void *c)
{
    hw_t *h = c;
    h->opens++;
    return h->fail_open ? AMUSANT_RESOURCE_LOW : AMUSANT_OK;
}
static amusant_status_t f_open_dump(void *c)
{
    hw_t *h = c;
    h->dump_opens++;
    return h->fail_open ? AMUSANT_RESOURCE_LOW : AMUSANT_OK;
}
static amusant_status_t f_arm(void *c)
{
    hw_t *h = c;
    h->arms++;
    if (h->fail_arm_at && h->arms == h->fail_arm_at) {
        return AMUSANT_IO_ERROR;
    }
    h->armed = true;
    note(h, 'a');
    return AMUSANT_OK;
}
static amusant_status_t f_take(void *c, const uint32_t **w, size_t *n)
{
    hw_t *h = c;
    if (!h->armed || !h->deliver) {
        return AMUSANT_PENDING;
    }
    h->deliver = false;
    h->armed = false;
    *w = h->cur;
    *n = h->cur_n;
    return AMUSANT_OK;
}
static void f_close(void *c)
{
    ((hw_t *)c)->closes++;
}
static bool f_stash(void *c, const uint32_t *w, size_t n, uint32_t t_ms)
{
    hw_t *h = c;
    (void)w;
    (void)n;
    note(h, 's');
    if (h->fail_stash) {
        return false;
    }
    if (h->stashes < 200) {
        h->stash_t[h->stashes] = t_ms;
    }
    h->stashes++;
    return true;
}
static void f_emit(void *c, uint32_t seq)
{
    hw_t *h = c;
    note(h, 'e');
    if (h->emits < 200) {
        h->emit_seq[h->emits] = seq;
    }
    h->emits++;
}
static uint32_t f_now(void *c)
{
    return ((hw_t *)c)->now;
}
static amusant_status_t f_tx_open(void *c)
{
    (void)c;
    return AMUSANT_OK;
}
static amusant_status_t f_tx_send(void *c, const uint32_t *w, size_t n, uint32_t t)
{
    (void)c, (void)w, (void)n, (void)t;
    return AMUSANT_OK;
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
} rig_t;

static void rig_init(rig_t *r, bool rail_allowed, bool with_hooks)
{
    memset(r, 0, sizeof(*r));
    amusant_ir_port_t p = {
        .rail_claim = f_rail_claim, .rail_release = f_rail_release, .audio_excl_begin = f_audio_begin,
        .audio_excl_end = f_audio_end, .audio_preempted = f_preempted, .rx_open = f_open, .rx_arm = f_arm,
        .rx_take = f_take, .rx_close = f_close, .tx_open = f_tx_open, .tx_send = f_tx_send, .tx_close = f_close,
        .now_ms = f_now, .ctx = &r->hw,
    };
    amusant_lease_init(&r->leases, (amusant_lock_port_t){lk_lock, lk_unlock, NULL});
    amusant_ir_init(&r->ir, &p, &r->leases, (amusant_ir_policy_t){.enabled = true, .rail_allowed = rail_allowed});
    if (with_hooks) {
        const amusant_ir_dump_port_t d = {f_open_dump, f_stash, f_emit};
        amusant_ir_set_dump_port(&r->ir, &d);
    }
}

static void assert_released(rig_t *r)
{
    CHECK(amusant_ir_state(&r->ir) == AMUSANT_IR_OFF);
    CHECK(!amusant_ir_release_pending(&r->ir));
    CHECK(amusant_lease_held(&r->leases) == 0);
    CHECK(!r->hw.rail_on);
    CHECK(r->hw.rail_claims == r->hw.rail_releases);
    CHECK(r->hw.audio_begins == r->hw.audio_ends);
}

/* One poll with an optional capture of n symbols delivered first. */
static amusant_status_t step(rig_t *r, size_t n, amusant_ir_learn_result_t *res)
{
    if (n) {
        r->hw.cur_n = n;
        for (size_t i = 0; i < n; i++) {
            r->hw.cur[i] = amusant_rmt_word(80, false, 1000, true);
        }
        r->hw.deliver = true;
    }
    r->hw.now += 10;
    return amusant_ir_learn_poll(&r->ir, res);
}

static void test_session_captures_rearm_before_print_and_end_on_time(void)
{
    rig_t r;
    rig_init(&r, true, true);
    CHECK(amusant_ir_dump_begin(&r.ir, 5000) == AMUSANT_PENDING);
    CHECK(amusant_ir_state(&r.ir) == AMUSANT_IR_RX_LEARN);
    CHECK(r.hw.dump_opens == 1 && r.hw.opens == 0 && r.hw.arms == 1);
    CHECK(amusant_lease_held(&r.leases) == (AMUSANT_LEASE_IR_RX | AMUSANT_LEASE_RAIL_5V | AMUSANT_LEASE_AUDIO_EXCL));
    amusant_ir_learn_result_t res;
    CHECK(step(&r, 0, &res) == AMUSANT_PENDING);
    for (int i = 0; i < 5; i++) {
        CHECK(step(&r, 40 + (size_t)i, &res) == AMUSANT_PENDING);
    }
    /* every capture: stash, re-arm, only then print */
    CHECK(strcmp(r.hw.log, "a" "sae" "sae" "sae" "sae" "sae") == 0);
    CHECK(r.hw.stashes == 5 && r.hw.emits == 5);
    for (int i = 0; i < 5; i++) {
        CHECK(r.hw.emit_seq[i] == (uint32_t)i + 1);
        CHECK(i == 0 || r.hw.stash_t[i] > r.hw.stash_t[i - 1]); /* relative, increasing ms */
    }
    r.hw.now += 6000;
    CHECK(step(&r, 0, &res) == AMUSANT_OK);
    CHECK(res.status == AMUSANT_OK && res.dump_captures == 5 && res.dump_dropped == 0);
    CHECK(res.dump_reason == AMUSANT_IR_DUMP_END_TIME);
    CHECK(r.hw.closes == 1);
    assert_released(&r);
    /* a learn afterwards is a normal learn again (the dump flag is gone) */
    CHECK(amusant_ir_learn_begin(&r.ir, 1000) == AMUSANT_PENDING && !r.ir.dump);
}

static void test_session_stops_at_the_capture_bound(void)
{
    rig_t r;
    rig_init(&r, true, true);
    CHECK(amusant_ir_dump_begin(&r.ir, 60000) == AMUSANT_PENDING);
    amusant_ir_learn_result_t res;
    amusant_status_t st = AMUSANT_PENDING;
    int polls = 0;
    while (st == AMUSANT_PENDING && polls < 200) {
        st = step(&r, 30, &res);
        polls++;
    }
    CHECK(st == AMUSANT_OK && polls == (int)AMUSANT_IR_DUMP_MAX_CAPTURES);
    CHECK(res.dump_captures == AMUSANT_IR_DUMP_MAX_CAPTURES && res.dump_reason == AMUSANT_IR_DUMP_END_MAX);
    CHECK(r.hw.emits == (int)AMUSANT_IR_DUMP_MAX_CAPTURES && r.hw.arms == (int)AMUSANT_IR_DUMP_MAX_CAPTURES); /* none after the last */
    assert_released(&r);
}

static void test_dropped_captures(void)
{
    rig_t r;
    rig_init(&r, true, true);
    CHECK(amusant_ir_dump_begin(&r.ir, 10000) == AMUSANT_PENDING);
    amusant_ir_learn_result_t res;
    CHECK(step(&r, AMUSANT_IR_DUMP_RX_WORDS, &res) == AMUSANT_PENDING); /* filled the buffer: cut, still printed */
    r.hw.fail_stash = true;
    CHECK(step(&r, 20, &res) == AMUSANT_PENDING);                        /* stash failed: lost */
    r.hw.fail_stash = false;
    CHECK(step(&r, 20, &res) == AMUSANT_PENDING);
    r.hw.now += 20000;
    CHECK(step(&r, 0, &res) == AMUSANT_OK);
    CHECK(res.dump_captures == 2 && res.dump_dropped == 2 && r.hw.emits == 2);
    assert_released(&r);
}

static void test_refusals_touch_no_hardware(void)
{
    rig_t r;
    rig_init(&r, false, true); /* rail not allowed */
    CHECK(amusant_ir_dump_begin(&r.ir, 10000) == AMUSANT_DENIED);
    CHECK(r.hw.audio_begins + r.hw.rail_claims + r.hw.dump_opens + r.hw.arms == 0 && amusant_lease_held(&r.leases) == 0);
    rig_init(&r, true, true);
    CHECK(amusant_ir_dump_begin(&r.ir, AMUSANT_IR_DUMP_MIN_MS - 1) == AMUSANT_INVALID);
    CHECK(amusant_ir_dump_begin(&r.ir, AMUSANT_IR_DUMP_MAX_MS + 1) == AMUSANT_INVALID);
    CHECK(r.hw.audio_begins + r.hw.rail_claims + r.hw.dump_opens == 0 && amusant_lease_held(&r.leases) == 0);
    rig_init(&r, true, false); /* a port without the dump hooks */
    CHECK(amusant_ir_dump_begin(&r.ir, 10000) == AMUSANT_UNSUPPORTED);
    CHECK(r.hw.audio_begins + r.hw.rail_claims + r.hw.dump_opens == 0 && amusant_lease_held(&r.leases) == 0);
    /* busy: a transaction runs */
    rig_init(&r, true, true);
    CHECK(amusant_ir_learn_begin(&r.ir, 1000) == AMUSANT_PENDING);
    CHECK(amusant_ir_dump_begin(&r.ir, 10000) == AMUSANT_BUSY);
    CHECK(amusant_ir_state(&r.ir) == AMUSANT_IR_RX_LEARN && r.hw.rail_claims == 1);
    /* busy: a dump runs, a second one is refused */
    rig_init(&r, true, true);
    CHECK(amusant_ir_dump_begin(&r.ir, 10000) == AMUSANT_PENDING);
    CHECK(amusant_ir_dump_begin(&r.ir, 10000) == AMUSANT_BUSY && r.hw.rail_claims == 1);
    amusant_ir_cancel(&r.ir);
    amusant_ir_learn_result_t res;
    CHECK(step(&r, 0, &res) == AMUSANT_CANCELLED && res.dump_reason == AMUSANT_IR_DUMP_END_CANCELLED);
    assert_released(&r);
    /* busy: the leases are held by someone else */
    rig_init(&r, true, true);
    CHECK(amusant_lease_try(&r.leases, AMUSANT_LEASE_RAIL_5V, AMUSANT_OWNER_IR));
    CHECK(amusant_ir_dump_begin(&r.ir, 10000) == AMUSANT_BUSY);
    CHECK(r.hw.audio_begins + r.hw.rail_claims + r.hw.dump_opens == 0);
}

static void test_start_failures_undo_exactly_what_was_acquired(void)
{
    rig_t r;
    rig_init(&r, true, true);
    r.hw.fail_audio = true; /* speaker in use: audio wins */
    CHECK(amusant_ir_dump_begin(&r.ir, 10000) == AMUSANT_BUSY);
    CHECK(r.hw.rail_claims == 0 && r.hw.audio_ends == 0);
    assert_released(&r);
    rig_init(&r, true, true);
    r.hw.fail_rail = true;
    CHECK(amusant_ir_dump_begin(&r.ir, 10000) == AMUSANT_UNAVAILABLE);
    CHECK(r.hw.audio_begins == 1 && r.hw.audio_ends == 1 && r.hw.rail_releases == 0 && r.hw.dump_opens == 0);
    assert_released(&r);
    rig_init(&r, true, true);
    r.hw.fail_open = true;
    CHECK(amusant_ir_dump_begin(&r.ir, 10000) == AMUSANT_RESOURCE_LOW);
    CHECK(r.hw.closes == 0 && r.hw.rail_claims == 1); /* the port frees its own buffers when its open fails */
    assert_released(&r);
    rig_init(&r, true, true);
    r.hw.fail_arm_at = 1;
    CHECK(amusant_ir_dump_begin(&r.ir, 10000) == AMUSANT_IO_ERROR);
    CHECK(r.hw.closes == 1);
    assert_released(&r);
}

static void test_failures_during_the_session(void)
{
    rig_t r;
    amusant_ir_learn_result_t res;
    rig_init(&r, true, true); /* re-arm fails after the first capture: that capture is still printed */
    CHECK(amusant_ir_dump_begin(&r.ir, 10000) == AMUSANT_PENDING);
    r.hw.fail_arm_at = 2;
    CHECK(step(&r, 25, &res) == AMUSANT_IO_ERROR);
    CHECK(res.dump_reason == AMUSANT_IR_DUMP_END_IO_ERROR && res.dump_captures == 1 && r.hw.emits == 1);
    assert_released(&r);
    rig_init(&r, true, true); /* audio takes the amp */
    CHECK(amusant_ir_dump_begin(&r.ir, 10000) == AMUSANT_PENDING);
    r.hw.preempted = true;
    CHECK(step(&r, 0, &res) == AMUSANT_PREEMPTED && res.dump_reason == AMUSANT_IR_DUMP_END_PREEMPTED);
    assert_released(&r);
    /* the rail release fails at the end: the claim and the rail lease are kept, the next start retries first */
    rig_init(&r, true, true);
    CHECK(amusant_ir_dump_begin(&r.ir, 10000) == AMUSANT_PENDING);
    r.hw.deny_release_once = true;
    amusant_ir_cancel(&r.ir);
    CHECK(step(&r, 0, &res) == AMUSANT_CANCELLED);
    CHECK(amusant_ir_release_pending(&r.ir) && r.hw.rail_on);
    CHECK((amusant_lease_held(&r.leases) & AMUSANT_LEASE_RAIL_5V) != 0);
    CHECK(amusant_ir_retry_release(&r.ir) == AMUSANT_OK);
    assert_released(&r);
    rig_init(&r, true, true);
    CHECK(amusant_ir_dump_begin(&r.ir, 10000) == AMUSANT_PENDING);
    r.hw.deny_release_once = true;
    amusant_ir_cancel(&r.ir);
    CHECK(step(&r, 0, &res) == AMUSANT_CANCELLED && amusant_ir_release_pending(&r.ir));
    CHECK(amusant_ir_dump_begin(&r.ir, 10000) == AMUSANT_PENDING); /* retried by the next start, then started */
    CHECK(r.hw.rail_claims == 2 && r.hw.rail_releases == 1);
}

/* ------------------------------------------------------------------ broker */

typedef struct {
    int replies;
    amusant_reply_t last;
} sink_reply_t;
static void on_reply(void *ctx, const amusant_reply_t *rep)
{
    sink_reply_t *s = ctx;
    s->replies++;
    s->last = *rep;
}

static void test_broker_admits_the_dump_for_the_bench_only(void)
{
    rig_t r;
    rig_init(&r, true, true);
    amusant_broker_t b;
    amusant_broker_init(&b, (amusant_lock_port_t){lk_lock, lk_unlock, NULL}, &r.ir, (amusant_record_port_t){NULL, NULL},
                        (amusant_broker_policy_t){.remote_enabled = true});
    sink_reply_t sink = {0};
    amusant_request_t q;
    memset(&q, 0, sizeof(q));
    q.id = 1;
    q.kind = AMUSANT_ACT_IR_DUMP;
    q.expires_ms = r.hw.now + 5000;
    q.done = on_reply;
    q.done_ctx = &sink;
    q.arg.learn.timeout_ms = 10000;
    for (int src = 0; src < (int)AMUSANT_SRC_COUNT_; src++) {
        if (src == (int)AMUSANT_SRC_BENCH) {
            continue;
        }
        q.source = (amusant_source_t)src;
        q.session_gen = b.session_gen;
        CHECK(amusant_broker_submit(&b, &q) == AMUSANT_DENIED); /* UI, rules and Muse never reach the dump */
    }
    q.source = AMUSANT_SRC_BENCH;
    q.arg.learn.timeout_ms = AMUSANT_IR_DUMP_MIN_MS - 1;
    CHECK(amusant_broker_submit(&b, &q) == AMUSANT_INVALID);
    q.arg.learn.timeout_ms = AMUSANT_IR_DUMP_MAX_MS + 1;
    CHECK(amusant_broker_submit(&b, &q) == AMUSANT_INVALID);
    CHECK(b.count == 0 && r.hw.rail_claims == 0);
    q.arg.learn.timeout_ms = 10000;
    CHECK(amusant_broker_submit(&b, &q) == AMUSANT_PENDING);
    uint32_t wait = 0;
    CHECK(amusant_broker_step(&b, &wait) && wait > 0 && sink.replies == 0); /* started, running */
    r.hw.cur_n = 12;
    for (int i = 0; i < 12; i++) {
        r.hw.cur[i] = amusant_rmt_word(80, false, 900, true);
    }
    r.hw.deliver = true;
    CHECK(amusant_broker_step(&b, &wait) && sink.replies == 0);
    CHECK(amusant_broker_cancel(&b, 1) == AMUSANT_OK);
    CHECK(!amusant_broker_step(&b, &wait) && sink.replies == 1);
    CHECK(sink.last.kind == AMUSANT_ACT_IR_DUMP && sink.last.status == AMUSANT_CANCELLED);
    CHECK(sink.last.dump_captures == 1 && sink.last.dump_reason == AMUSANT_IR_DUMP_END_CANCELLED);
    assert_released(&r);
    /* denied by policy at the broker (rail not allowed) comes back as the status, nothing was touched */
    rig_init(&r, false, true);
    amusant_broker_init(&b, (amusant_lock_port_t){lk_lock, lk_unlock, NULL}, &r.ir, (amusant_record_port_t){NULL, NULL},
                        (amusant_broker_policy_t){0});
    sink.replies = 0;
    q.expires_ms = r.hw.now + 5000;
    CHECK(amusant_broker_submit(&b, &q) == AMUSANT_PENDING);
    amusant_broker_step(&b, &wait);
    CHECK(sink.replies == 1 && sink.last.status == AMUSANT_DENIED && r.hw.rail_claims == 0);
}

int main(void)
{
    test_emit_chunks_every_capture_in_full();
    test_emit_edges();
    test_session_captures_rearm_before_print_and_end_on_time();
    test_session_stops_at_the_capture_bound();
    test_dropped_captures();
    test_refusals_touch_no_hardware();
    test_start_failures_undo_exactly_what_was_acquired();
    test_failures_during_the_session();
    test_broker_admits_the_dump_for_the_bench_only();
    printf("amusant_ir_dump_test: %d checks, %d failure(s)\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}

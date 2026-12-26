/*
 * Host tests for the external IR receiver on Grove G10 (CONFIG_AMUSANT_IR_EXT_RX, task 23; requirements 4.14 and 4.15,
 * design.md sections 8.11 and 10; docs/v2/ir-ext-rx.md): the pin ownership layer (amusant_ir_ext_rx.c), the external learn
 * in the IR service (amusant_ir.c) and its broker action (amusant_broker.c).
 * Build and run: python tests/v2/run_host_c_tests.py (this test is compiled with -DCONFIG_AMUSANT_IR_EXT_RX=1).
 *
 * The code under test is the real code. Only the hardware is faked: the service port counts every call, and the pin port
 * records the pin number and the kind of every call and counts a violation on a call for a pin the calling gate does not
 * own. The pin port has no function that could make a pin an output, so "never an output" is also a property of its
 * type (checked below by its size). Nothing here touches hardware.
 */
#include "amusant_broker.h"
#include "amusant_ir.h"
#include "amusant_ir_ext_rx.h"
#include "amusant_lease.h"
#include "amusant_nec.h"
#include <stdint.h>
#include <stdio.h>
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

#define G9 AMUSANT_GROVE_G9_GPIO
#define G10 AMUSANT_GROVE_G10_GPIO

/* The port is three functions and a context: adding anything that could drive a pin changes its size. */
_Static_assert(sizeof(amusant_ir_ext_rx_port_t) == 4 * sizeof(void *), "the pin port must stay input-only");
_Static_assert(AMUSANT_IR_EXT_RX_GPIO == AMUSANT_GROVE_G10_GPIO, "the receiver gate owns G10");
_Static_assert(AMUSANT_GROVE_G9_GPIO != AMUSANT_GROVE_G10_GPIO, "G9 and G10 differ");

/* ------------------------------------------------------------------ fake pins */

typedef enum { OP_OPEN, OP_CLOSE, OP_RELEASE, OP_TX_DRIVE_LOW, OP_TX_RMT, OP_TX_BACK } op_kind_t;
typedef enum { GATE_RX, GATE_TX } gate_t;
typedef struct {
    op_kind_t kind;
    int pin;
    gate_t gate;
} pin_op_t;
/* UNTOUCHED: no call ever. UNCONFIGURED: released or never opened (input and output disabled, no pull). */
typedef enum { PIN_UNTOUCHED, PIN_UNCONFIGURED, PIN_RMT_INPUT, PIN_INPUT_LEFT_ON, PIN_OUTPUT_LOW, PIN_RMT_TX } pin_state_t;

typedef struct {
    pin_op_t ops[64];
    int n;
    int violations;
    pin_state_t g9, g10;
    bool fail_open;
} pins_t;

static void rec(pins_t *p, op_kind_t kind, int pin, gate_t gate)
{
    if (p->n < 64) {
        p->ops[p->n] = (pin_op_t){kind, pin, gate};
    }
    p->n++;
    if ((gate == GATE_RX && pin != G10) || (gate == GATE_TX && pin != G9)) {
        p->violations++; /* a gate called a pin it does not own */
    }
}
static int count_ops(const pins_t *p, op_kind_t kind, int pin)
{
    int c = 0;
    for (int i = 0; i < p->n && i < 64; i++) {
        c += (p->ops[i].kind == kind && p->ops[i].pin == pin);
    }
    return c;
}
static int ops_on_pin(const pins_t *p, int pin)
{
    int c = 0;
    for (int i = 0; i < p->n && i < 64; i++) {
        c += (p->ops[i].pin == pin);
    }
    return c;
}

static amusant_status_t p_open(void *c, int gpio)
{
    pins_t *p = c;
    rec(p, OP_OPEN, gpio, GATE_RX);
    p->g10 = PIN_RMT_INPUT; /* the driver enables the pad's input first, then may fail */
    if (p->fail_open) {
        p->g10 = PIN_INPUT_LEFT_ON;
        return AMUSANT_IO_ERROR;
    }
    return AMUSANT_OK;
}
static void p_close(void *c, int gpio)
{
    pins_t *p = c;
    rec(p, OP_CLOSE, gpio, GATE_RX);
    if (p->g10 == PIN_RMT_INPUT) {
        p->g10 = PIN_INPUT_LEFT_ON; /* deleting the channel leaves the pad's input enabled (v6.0.3 rmt_rx.c) */
    }
}
static void p_release(void *c, int gpio)
{
    pins_t *p = c;
    rec(p, OP_RELEASE, gpio, GATE_RX);
    p->g10 = PIN_UNCONFIGURED;
}

/* The task 21 emitter gate does not exist yet: this is the owner of G9 that the table of design 8.11 describes, reduced to
 * the three states the table names. It proves that the receiver gate's calls and G9's never mix. */
static void tx_gate_boot(pins_t *p)
{
    rec(p, OP_TX_DRIVE_LOW, G9, GATE_TX);
    p->g9 = PIN_OUTPUT_LOW;
}

/* ------------------------------------------------------------------ fake service port */

typedef struct {
    pins_t pins;
    amusant_ir_ext_rx_t ext;
    amusant_lease_mgr_t *leases;
    uint32_t now;
    int rail_claims, rail_releases, audio_begins, audio_ends, builtin_opens, ext_opens, closes, arms;
    int tx_opens, tx_closes, tx_sends;
    int ext_summaries, builtin_summaries;
    amusant_status_t last_summary_status;
    uint32_t leases_at_ext_open, leases_at_builtin_open;
    bool tx_gate_on;
    bool fail_audio, fail_rail, fail_arm_at_begin, fail_take, preempted, armed, deliver;
    int fail_arm_n; /* the Nth arm fails (1-based; 0: never) */
    bool rail_on;
    size_t cur_n;
    uint32_t cur[AMUSANT_IR_RX_MAX_WORDS];
} hw_t;

static amusant_ir_ext_rx_port_t pin_port(hw_t *h)
{
    return (amusant_ir_ext_rx_port_t){p_open, p_close, p_release, &h->pins};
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
static amusant_status_t f_open(void *c) /* the built-in receiver: no pin of this gate */
{
    hw_t *h = c;
    h->builtin_opens++;
    h->leases_at_builtin_open = amusant_lease_held(h->leases);
    return AMUSANT_OK;
}
static amusant_status_t f_open_ext(void *c)
{
    hw_t *h = c;
    h->ext_opens++;
    h->leases_at_ext_open = amusant_lease_held(h->leases);
    amusant_ir_ext_rx_port_t pp = pin_port(h);
    return amusant_ir_ext_rx_open(&h->ext, &pp); /* what the ESP binding does */
}
static amusant_status_t f_arm(void *c)
{
    hw_t *h = c;
    h->arms++;
    if (h->fail_arm_n && h->arms == h->fail_arm_n) {
        return AMUSANT_IO_ERROR;
    }
    h->armed = true;
    return AMUSANT_OK;
}
static amusant_status_t f_take(void *c, const uint32_t **w, size_t *n)
{
    hw_t *h = c;
    if (h->fail_take) {
        return AMUSANT_IO_ERROR;
    }
    if (!h->armed || !h->deliver) {
        return AMUSANT_PENDING;
    }
    h->deliver = false;
    h->armed = false;
    *w = h->cur;
    *n = h->cur_n;
    return AMUSANT_OK;
}
static void f_close(void *c) /* shared by both receivers, as in the ESP binding: closes whichever is open */
{
    hw_t *h = c;
    h->closes++;
    amusant_ir_ext_rx_port_t pp = pin_port(h);
    amusant_ir_ext_rx_close(&h->ext, &pp);
}
static amusant_status_t f_tx_open(void *c)
{
    hw_t *h = c;
    h->tx_opens++;
    if (h->tx_gate_on) {
        rec(&h->pins, OP_TX_RMT, G9, GATE_TX);
        h->pins.g9 = PIN_RMT_TX;
    }
    return AMUSANT_OK;
}
static amusant_status_t f_tx_send(void *c, const uint32_t *w, size_t n, uint32_t t)
{
    (void)w, (void)n, (void)t;
    ((hw_t *)c)->tx_sends++;
    return AMUSANT_OK;
}
static void f_tx_close(void *c)
{
    hw_t *h = c;
    h->tx_closes++;
    if (h->tx_gate_on) {
        rec(&h->pins, OP_TX_BACK, G9, GATE_TX);
        h->pins.g9 = PIN_OUTPUT_LOW;
    }
}
static uint32_t f_now(void *c)
{
    return ((hw_t *)c)->now;
}
static void f_summary(void *c, const amusant_ir_learn_result_t *res)
{
    hw_t *h = c;
    if (res->ext) {
        h->ext_summaries++;
    } else {
        h->builtin_summaries++;
    }
    h->last_summary_status = res->status;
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

static void rig_init(rig_t *r, bool rail_allowed, bool with_ext_hook)
{
    memset(r, 0, sizeof(*r));
    r->hw.leases = &r->leases;
    r->hw.pins.g9 = PIN_UNTOUCHED;
    r->hw.pins.g10 = PIN_UNCONFIGURED; /* the chip default: nothing configured it */
    amusant_ir_port_t p = {
        .rail_claim = f_rail_claim, .rail_release = f_rail_release, .audio_excl_begin = f_audio_begin,
        .audio_excl_end = f_audio_end, .audio_preempted = f_preempted, .rx_open = f_open, .rx_arm = f_arm,
        .rx_take = f_take, .rx_close = f_close, .tx_open = f_tx_open, .tx_send = f_tx_send, .tx_close = f_tx_close,
        .rx_summary = f_summary, .now_ms = f_now, .ctx = &r->hw,
    };
    if (with_ext_hook) {
        p.rx_open_ext = f_open_ext;
    }
    amusant_lease_init(&r->leases, (amusant_lock_port_t){lk_lock, lk_unlock, NULL});
    amusant_ir_init(&r->ir, &p, &r->leases, (amusant_ir_policy_t){.enabled = true, .rail_allowed = rail_allowed, .rx_mark_level = false});
}

/* After any learn, whatever its end: everything released, the pin back as an unconfigured input, no rail touched. */
static void assert_ext_clean(rig_t *r)
{
    CHECK(amusant_ir_state(&r->ir) == AMUSANT_IR_OFF);
    CHECK(!amusant_ir_release_pending(&r->ir));
    CHECK(amusant_lease_held(&r->leases) == 0);
    CHECK(r->hw.rail_claims == 0 && r->hw.rail_releases == 0 && !r->hw.rail_on); /* no EXT_5V claim, ever */
    CHECK(r->hw.audio_begins == r->hw.audio_ends);
    CHECK(!amusant_ir_ext_rx_is_open(&r->hw.ext));
    CHECK(r->hw.pins.g10 == PIN_UNCONFIGURED);
    CHECK(count_ops(&r->hw.pins, OP_OPEN, G10) == count_ops(&r->hw.pins, OP_RELEASE, G10));
    CHECK(count_ops(&r->hw.pins, OP_OPEN, G10) == count_ops(&r->hw.pins, OP_CLOSE, G10));
    CHECK(r->hw.pins.violations == 0);
    CHECK(ops_on_pin(&r->hw.pins, G9) == 0); /* this gate never touches G9 */
}

/* A NEC frame as the receiver delivers it: mark low (level 0), space high, a last space of 0. */
static size_t nec_words(const amusant_nec_frame_t *f, uint32_t *w)
{
    amusant_ir_pulse_t p[AMUSANT_NEC_FRAME_PAIRS];
    size_t n = amusant_nec_encode_pulses(f, p, AMUSANT_NEC_FRAME_PAIRS);
    for (size_t i = 0; i < n; i++) {
        w[i] = amusant_rmt_word(p[i].mark_us, false, p[i].space_us, true);
    }
    return n;
}
static void deliver_nec(rig_t *r, const amusant_nec_frame_t *f)
{
    r->hw.cur_n = nec_words(f, r->hw.cur);
    r->hw.deliver = true;
}
/* n pairs, first mark `first_mark`, the rest 560/560 (not NEC: wrong length), the last space 0. */
static void deliver_pairs(rig_t *r, size_t n, uint32_t first_mark)
{
    for (size_t i = 0; i < n; i++) {
        r->hw.cur[i] = amusant_rmt_word(i == 0 ? first_mark : 560, false, i + 1 == n ? 0 : 560, true);
    }
    r->hw.cur_n = n;
    r->hw.deliver = true;
}
static amusant_status_t poll(rig_t *r, amusant_ir_learn_result_t *res)
{
    r->hw.now += 10;
    return amusant_ir_learn_poll(&r->ir, res);
}

static const amusant_nec_frame_t k_frame = {.address = 0x20, .command = 0x0F, .variant = AMUSANT_NEC_STANDARD};

/* ------------------------------------------------------------------ pin layer */

static void test_pin_layer_unit(void)
{
    hw_t h;
    memset(&h, 0, sizeof(h));
    h.pins.g10 = PIN_UNCONFIGURED;
    amusant_ir_ext_rx_port_t pp = pin_port(&h);
    CHECK(h.pins.n == 0); /* nothing runs at boot: no init call exists */
    CHECK(amusant_ir_ext_rx_open(&h.ext, &pp) == AMUSANT_OK && amusant_ir_ext_rx_is_open(&h.ext));
    CHECK(h.pins.g10 == PIN_RMT_INPUT && h.pins.n == 1 && h.pins.ops[0].kind == OP_OPEN && h.pins.ops[0].pin == G10);
    CHECK(amusant_ir_ext_rx_open(&h.ext, &pp) == AMUSANT_BUSY && h.pins.n == 1); /* a second open touches nothing */
    amusant_ir_ext_rx_close(&h.ext, &pp);
    CHECK(h.pins.n == 3 && h.pins.ops[1].kind == OP_CLOSE && h.pins.ops[2].kind == OP_RELEASE); /* channel first, then the pin */
    CHECK(h.pins.g10 == PIN_UNCONFIGURED && !amusant_ir_ext_rx_is_open(&h.ext));
    amusant_ir_ext_rx_close(&h.ext, &pp); /* idempotent */
    CHECK(h.pins.n == 3);
    /* a failed open: the channel is closed and the pin released before it returns */
    h.pins.fail_open = true;
    CHECK(amusant_ir_ext_rx_open(&h.ext, &pp) == AMUSANT_IO_ERROR && !amusant_ir_ext_rx_is_open(&h.ext));
    CHECK(h.pins.n == 6 && h.pins.ops[3].kind == OP_OPEN && h.pins.ops[4].kind == OP_CLOSE && h.pins.ops[5].kind == OP_RELEASE);
    CHECK(h.pins.g10 == PIN_UNCONFIGURED && h.pins.violations == 0);
    /* a port with a missing function, or no port: refused before any call */
    int before = h.pins.n;
    amusant_ir_ext_rx_port_t bad = pp;
    bad.pin_release = NULL;
    CHECK(amusant_ir_ext_rx_open(&h.ext, &bad) == AMUSANT_INVALID && amusant_ir_ext_rx_open(&h.ext, NULL) == AMUSANT_INVALID);
    CHECK(h.pins.n == before);
    for (int i = 0; i < h.pins.n && i < 64; i++) {
        CHECK(h.pins.ops[i].pin == G10 && h.pins.ops[i].gate == GATE_RX); /* only the owned pin, only the three input-side ops */
        CHECK(h.pins.ops[i].kind == OP_OPEN || h.pins.ops[i].kind == OP_CLOSE || h.pins.ops[i].kind == OP_RELEASE);
    }
}

/* ------------------------------------------------------------------ the four gate combinations (design 8.11) */

typedef struct {
    pin_state_t boot, send, builtin_learn, ext_learn, after;
} phases_t;

/* Runs boot, a send, a learn with the built-in receiver, a learn with the external receiver (when the RX gate is on)
 * and an error path, recording the state of both pins in each phase. */
static void run_phases(bool tx_on, bool rx_on, phases_t *g9, phases_t *g10, rig_t *r)
{
    rig_init(r, true, rx_on); /* gate off: no rx_open_ext hook, as in an image without the code */
    r->hw.tx_gate_on = tx_on;
    if (tx_on) {
        tx_gate_boot(&r->hw.pins); /* boot: G9 output-low */
    }
    g9->boot = r->hw.pins.g9;
    g10->boot = r->hw.pins.g10;
    amusant_ir_learn_result_t res;
    /* send (rail claimed) */
    CHECK(amusant_ir_send(&r->ir, &k_frame, 0) == AMUSANT_SENT);
    g9->send = r->hw.pins.g9; /* sampled after: a send is synchronous; the RMT TX state is checked below through the ops */
    g10->send = r->hw.pins.g10;
    /* learn with the built-in receiver (rail claimed) */
    CHECK(amusant_ir_learn_begin(&r->ir, 1000) == AMUSANT_PENDING);
    g9->builtin_learn = r->hw.pins.g9;
    g10->builtin_learn = r->hw.pins.g10;
    amusant_ir_cancel(&r->ir);
    CHECK(poll(r, &res) == AMUSANT_CANCELLED);
    /* learn with the external receiver, or not available */
    if (rx_on) {
        CHECK(amusant_ir_ext_learn_begin(&r->ir, 1000) == AMUSANT_PENDING);
        g9->ext_learn = r->hw.pins.g9;
        g10->ext_learn = r->hw.pins.g10;
        r->hw.fail_take = true; /* an error path */
        CHECK(poll(r, &res) == AMUSANT_IO_ERROR);
        r->hw.fail_take = false;
    } else {
        CHECK(amusant_ir_ext_learn_begin(&r->ir, 1000) == AMUSANT_UNSUPPORTED); /* not available */
        g9->ext_learn = r->hw.pins.g9;
        g10->ext_learn = r->hw.pins.g10;
    }
    g9->after = r->hw.pins.g9;
    g10->after = r->hw.pins.g10;
    CHECK(r->hw.pins.violations == 0);
}

static void test_four_gate_combinations(void)
{
    for (int combo = 0; combo < 4; combo++) {
        const bool tx_on = combo & 1, rx_on = combo & 2;
        rig_t r;
        phases_t g9, g10;
        memset(&g9, 0, sizeof(g9));
        memset(&g10, 0, sizeof(g10));
        run_phases(tx_on, rx_on, &g9, &g10, &r);
        /* G10: unconfigured at boot, during a send and during a built-in learn; an RMT RX input only during an external
         * learn; back to unconfigured on every exit path. With the gate off it is never called. */
        CHECK(g10.boot == PIN_UNCONFIGURED && g10.send == PIN_UNCONFIGURED && g10.builtin_learn == PIN_UNCONFIGURED);
        CHECK(g10.ext_learn == (rx_on ? PIN_RMT_INPUT : PIN_UNCONFIGURED));
        CHECK(g10.after == PIN_UNCONFIGURED);
        CHECK(ops_on_pin(&r.hw.pins, G10) == (rx_on ? 3 : 0)); /* open, close, release: one external learn */
        /* G9: untouched when the emitter gate is off; output-low when it is on, RMT TX during a send, low again after */
        if (tx_on) {
            CHECK(g9.boot == PIN_OUTPUT_LOW && g9.send == PIN_OUTPUT_LOW && g9.builtin_learn == PIN_OUTPUT_LOW);
            CHECK(g9.ext_learn == PIN_OUTPUT_LOW && g9.after == PIN_OUTPUT_LOW);
            CHECK(count_ops(&r.hw.pins, OP_TX_RMT, G9) == 1 && count_ops(&r.hw.pins, OP_TX_BACK, G9) == 1);
        } else {
            CHECK(g9.boot == PIN_UNTOUCHED && g9.send == PIN_UNTOUCHED && g9.builtin_learn == PIN_UNTOUCHED);
            CHECK(g9.ext_learn == PIN_UNTOUCHED && g9.after == PIN_UNTOUCHED);
            CHECK(ops_on_pin(&r.hw.pins, G9) == 0);
        }
        /* every call of the receiver gate is on G10 and every call of the emitter gate on G9 (violations stay 0) */
        for (int i = 0; i < r.hw.pins.n && i < 64; i++) {
            CHECK(r.hw.pins.ops[i].gate == (r.hw.pins.ops[i].pin == G9 ? GATE_TX : GATE_RX));
        }
    }
}

/* ------------------------------------------------------------------ the external learn */

static void test_ext_nec_learn_success(void)
{
    rig_t r;
    rig_init(&r, true, true);
    CHECK(r.hw.pins.n == 0 && r.hw.pins.g10 == PIN_UNCONFIGURED); /* boot, and every phase before the learn */
    CHECK(amusant_ir_ext_learn_begin(&r.ir, 5000) == AMUSANT_PENDING);
    CHECK(amusant_ir_state(&r.ir) == AMUSANT_IR_RX_LEARN);
    /* no rail: leases are the receiver and the amplifier exclusion only, the claim hook was never called */
    CHECK(amusant_lease_held(&r.leases) == (AMUSANT_LEASE_IR_RX | AMUSANT_LEASE_AUDIO_EXCL));
    CHECK(r.hw.leases_at_ext_open == (AMUSANT_LEASE_IR_RX | AMUSANT_LEASE_AUDIO_EXCL));
    CHECK(r.hw.rail_claims == 0 && r.hw.audio_begins == 1 && r.hw.ext_opens == 1 && r.hw.builtin_opens == 0 && r.hw.arms == 1);
    CHECK(r.hw.pins.g10 == PIN_RMT_INPUT);
    amusant_ir_learn_result_t res;
    CHECK(poll(&r, &res) == AMUSANT_PENDING);
    deliver_nec(&r, &k_frame);
    CHECK(poll(&r, &res) == AMUSANT_OK);
    CHECK(res.status == AMUSANT_OK && res.ext && res.rejected == 0);
    CHECK(res.frame.address == k_frame.address && res.frame.command == k_frame.command && res.frame.variant == AMUSANT_NEC_STANDARD);
    CHECK(r.hw.closes == 1 && r.hw.arms == 1); /* decoded at the first press: no re-arm */
    CHECK(r.hw.ext_summaries == 1 && r.hw.builtin_summaries == 0 && r.hw.last_summary_status == AMUSANT_OK);
    assert_ext_clean(&r);
    /* extended NEC works the same */
    const amusant_nec_frame_t ext = {.address = 0x1234, .command = 0x56, .variant = AMUSANT_NEC_EXTENDED};
    CHECK(amusant_ir_ext_learn_begin(&r.ir, 5000) == AMUSANT_PENDING);
    deliver_nec(&r, &ext);
    CHECK(poll(&r, &res) == AMUSANT_OK && res.frame.address == 0x1234 && res.frame.variant == AMUSANT_NEC_EXTENDED);
    CHECK(r.hw.ext_summaries == 2);
    assert_ext_clean(&r);
    CHECK(r.ir.stats.learn_ok == 2);
}

static void test_rejects_then_success_and_the_bound(void)
{
    rig_t r;
    amusant_ir_learn_result_t res;
    rig_init(&r, true, true);
    CHECK(amusant_ir_ext_learn_begin(&r.ir, 5000) == AMUSANT_PENDING);
    deliver_pairs(&r, 5, 560); /* noise: wrong length */
    CHECK(poll(&r, &res) == AMUSANT_PENDING && r.hw.arms == 2 && r.hw.pins.g10 == PIN_RMT_INPUT);
    const uint32_t rep[2] = {amusant_rmt_word(9000, false, 2250, true), amusant_rmt_word(560, false, 0, true)};
    memcpy(r.hw.cur, rep, sizeof(rep)); /* a repeat-only capture is never learned */
    r.hw.cur_n = 2;
    r.hw.deliver = true;
    CHECK(poll(&r, &res) == AMUSANT_PENDING && r.hw.arms == 3);
    deliver_nec(&r, &k_frame);
    CHECK(poll(&r, &res) == AMUSANT_OK && res.rejected == 2 && res.ext);
    assert_ext_clean(&r);
    /* sixteen rejected captures end the learn as for the built-in receiver */
    CHECK(amusant_ir_ext_learn_begin(&r.ir, 10000) == AMUSANT_PENDING);
    amusant_status_t st = AMUSANT_PENDING;
    int n = 0;
    while (st == AMUSANT_PENDING && n < 40) {
        deliver_pairs(&r, 5, 560);
        st = poll(&r, &res);
        n++;
    }
    CHECK(st == AMUSANT_INVALID && n == (int)AMUSANT_IR_LEARN_MAX_CAPTURES && res.rejected == AMUSANT_IR_LEARN_MAX_CAPTURES);
    CHECK(res.last_reject == AMUSANT_NEC_BAD_LENGTH && res.ext);
    assert_ext_clean(&r);
}

static void test_exit_paths_release_the_pin(void)
{
    rig_t r;
    amusant_ir_learn_result_t res;
    /* timeout */
    rig_init(&r, true, true);
    CHECK(amusant_ir_ext_learn_begin(&r.ir, 2000) == AMUSANT_PENDING);
    CHECK(poll(&r, &res) == AMUSANT_PENDING);
    r.hw.now += 2500;
    CHECK(poll(&r, &res) == AMUSANT_TIMEOUT && res.ext);
    CHECK(r.hw.ext_summaries == 1 && r.hw.last_summary_status == AMUSANT_TIMEOUT);
    assert_ext_clean(&r);
    CHECK(amusant_ir_ext_learn_begin(&r.ir, 2000) == AMUSANT_PENDING); /* the next learn works */
    amusant_ir_cancel(&r.ir);
    /* cancel */
    CHECK(poll(&r, &res) == AMUSANT_CANCELLED && res.ext);
    CHECK(r.hw.ext_summaries == 2 && r.hw.last_summary_status == AMUSANT_CANCELLED);
    assert_ext_clean(&r);
    /* preempt: audio takes the amplifier */
    rig_init(&r, true, true);
    CHECK(amusant_ir_ext_learn_begin(&r.ir, 2000) == AMUSANT_PENDING);
    r.hw.preempted = true;
    CHECK(poll(&r, &res) == AMUSANT_PREEMPTED);
    assert_ext_clean(&r);
    /* error while receiving */
    rig_init(&r, true, true);
    CHECK(amusant_ir_ext_learn_begin(&r.ir, 2000) == AMUSANT_PENDING);
    r.hw.fail_take = true;
    CHECK(poll(&r, &res) == AMUSANT_IO_ERROR);
    assert_ext_clean(&r);
    /* error re-arming after a rejected capture */
    rig_init(&r, true, true);
    CHECK(amusant_ir_ext_learn_begin(&r.ir, 5000) == AMUSANT_PENDING);
    r.hw.fail_arm_n = 2;
    deliver_pairs(&r, 5, 560);
    CHECK(poll(&r, &res) == AMUSANT_IO_ERROR);
    assert_ext_clean(&r);
    /* error arming at the start: the channel is open, so it is closed and the pin released */
    rig_init(&r, true, true);
    r.hw.fail_arm_n = 1;
    CHECK(amusant_ir_ext_learn_begin(&r.ir, 5000) == AMUSANT_IO_ERROR);
    CHECK(r.hw.closes == 1 && r.hw.ext_summaries == 1 && r.hw.last_summary_status == AMUSANT_IO_ERROR);
    assert_ext_clean(&r);
    /* the channel cannot be opened: the open itself cleans the pin, the service has no HAVE_RX and calls no close */
    rig_init(&r, true, true);
    r.hw.pins.fail_open = true;
    CHECK(amusant_ir_ext_learn_begin(&r.ir, 5000) == AMUSANT_IO_ERROR);
    CHECK(r.hw.closes == 0 && r.hw.arms == 0 && r.hw.ext_summaries == 1);
    CHECK(count_ops(&r.hw.pins, OP_RELEASE, G10) == 1 && r.hw.pins.g10 == PIN_UNCONFIGURED);
    r.hw.pins.fail_open = false; /* and the next learn works */
    CHECK(amusant_ir_ext_learn_begin(&r.ir, 5000) == AMUSANT_PENDING);
    amusant_ir_cancel(&r.ir);
    CHECK(poll(&r, &res) == AMUSANT_CANCELLED);
    CHECK(amusant_lease_held(&r.leases) == 0 && r.hw.pins.g10 == PIN_UNCONFIGURED && r.hw.pins.violations == 0);
    /* the speaker is in use: refused before the pin is ever touched */
    rig_init(&r, true, true);
    r.hw.fail_audio = true;
    CHECK(amusant_ir_ext_learn_begin(&r.ir, 5000) == AMUSANT_BUSY);
    CHECK(r.hw.pins.n == 0 && r.hw.ext_opens == 0 && r.hw.audio_ends == 0 && r.hw.ext_summaries == 1);
    assert_ext_clean(&r);
}

static void test_long_frame_is_unsupported(void)
{
    rig_t r;
    amusant_ir_learn_result_t res;
    rig_init(&r, true, true);
    CHECK(amusant_ir_ext_learn_begin(&r.ir, 5000) == AMUSANT_PENDING);
    deliver_pairs(&r, AMUSANT_IR_RX_MAX_WORDS, 3400); /* a capture the buffer cut: an A/C-style frame */
    CHECK(poll(&r, &res) == AMUSANT_UNSUPPORTED);
    CHECK(res.ext && res.rejected == 1 && res.last_reject == AMUSANT_NEC_BAD_LENGTH);
    CHECK(r.hw.ext_summaries == 1 && r.hw.last_summary_status == AMUSANT_UNSUPPORTED && r.hw.arms == 1);
    assert_ext_clean(&r);
    /* just over a NEC frame with a header-sized first mark: also unsupported, at once */
    CHECK(amusant_ir_ext_learn_begin(&r.ir, 5000) == AMUSANT_PENDING);
    deliver_pairs(&r, AMUSANT_NEC_FRAME_PAIRS + 1, 9000);
    CHECK(poll(&r, &res) == AMUSANT_UNSUPPORTED);
    assert_ext_clean(&r);
    /* the same length led by a glitch-sized mark is an ordinary reject: the learn keeps listening */
    CHECK(amusant_ir_ext_learn_begin(&r.ir, 5000) == AMUSANT_PENDING);
    deliver_pairs(&r, 40, 500);
    CHECK(poll(&r, &res) == AMUSANT_PENDING && r.ir.rejected == 1);
    deliver_pairs(&r, AMUSANT_NEC_FRAME_PAIRS, 3400); /* the exact NEC length with a wrong leader: not a long frame */
    CHECK(poll(&r, &res) == AMUSANT_PENDING && r.ir.rejected == 2 && r.ir.last_reject == AMUSANT_NEC_BAD_LEADER);
    deliver_nec(&r, &k_frame);
    CHECK(poll(&r, &res) == AMUSANT_OK);
    assert_ext_clean(&r);
    /* the built-in receiver never ends a learn as unsupported: a long capture is an ordinary reject there */
    CHECK(amusant_ir_learn_begin(&r.ir, 5000) == AMUSANT_PENDING);
    deliver_pairs(&r, AMUSANT_IR_RX_MAX_WORDS, 3400);
    CHECK(poll(&r, &res) == AMUSANT_PENDING && !res.ext);
    amusant_ir_cancel(&r.ir);
    CHECK(poll(&r, &res) == AMUSANT_CANCELLED && !res.ext);
}

static void test_refusals_touch_no_pin(void)
{
    rig_t r;
    /* rail switch off in this image: denied before any call (the gate depends on it) */
    rig_init(&r, false, true);
    CHECK(amusant_ir_ext_learn_begin(&r.ir, 5000) == AMUSANT_DENIED);
    CHECK(r.hw.pins.n == 0 && r.hw.audio_begins == 0 && amusant_lease_held(&r.leases) == 0);
    /* a port without the hook (an image that links no external receiver code) */
    rig_init(&r, true, false);
    CHECK(amusant_ir_ext_learn_begin(&r.ir, 5000) == AMUSANT_UNSUPPORTED);
    CHECK(r.hw.pins.n == 0 && r.hw.audio_begins == 0 && amusant_lease_held(&r.leases) == 0);
    /* bad timeouts */
    rig_init(&r, true, true);
    CHECK(amusant_ir_ext_learn_begin(&r.ir, AMUSANT_IR_LEARN_TIMEOUT_MIN_MS - 1) == AMUSANT_INVALID);
    CHECK(amusant_ir_ext_learn_begin(&r.ir, AMUSANT_IR_LEARN_TIMEOUT_MAX_MS + 1) == AMUSANT_INVALID);
    CHECK(r.hw.pins.n == 0 && r.hw.audio_begins == 0);
    /* one IR transaction at a time: a running built-in learn, a running external learn, a held lease */
    rig_init(&r, true, true);
    CHECK(amusant_ir_learn_begin(&r.ir, 5000) == AMUSANT_PENDING);
    CHECK(amusant_ir_ext_learn_begin(&r.ir, 5000) == AMUSANT_BUSY && r.hw.pins.n == 0 && r.hw.rail_claims == 1);
    rig_init(&r, true, true);
    CHECK(amusant_ir_ext_learn_begin(&r.ir, 5000) == AMUSANT_PENDING);
    CHECK(amusant_ir_learn_begin(&r.ir, 5000) == AMUSANT_BUSY && r.hw.rail_claims == 0);
    CHECK(amusant_ir_send(&r.ir, &k_frame, 0) == AMUSANT_BUSY && r.hw.tx_opens == 0 && r.hw.rail_claims == 0);
    CHECK(amusant_ir_ext_learn_begin(&r.ir, 5000) == AMUSANT_BUSY && r.hw.pins.n == 1);
    rig_init(&r, true, true);
    CHECK(amusant_lease_try(&r.leases, AMUSANT_LEASE_IR_RX, AMUSANT_OWNER_IR));
    CHECK(amusant_ir_ext_learn_begin(&r.ir, 5000) == AMUSANT_BUSY && r.hw.pins.n == 0 && r.hw.audio_begins == 0);
}

static void test_send_and_builtin_learn_leave_g10_alone(void)
{
    rig_t r;
    amusant_ir_learn_result_t res;
    rig_init(&r, true, true);
    CHECK(amusant_ir_send(&r.ir, &k_frame, 0) == AMUSANT_SENT);
    CHECK(amusant_ir_learn_begin(&r.ir, 5000) == AMUSANT_PENDING);
    CHECK(amusant_lease_held(&r.leases) == (AMUSANT_LEASE_IR_RX | AMUSANT_LEASE_RAIL_5V | AMUSANT_LEASE_AUDIO_EXCL));
    CHECK(r.hw.leases_at_builtin_open == (AMUSANT_LEASE_IR_RX | AMUSANT_LEASE_RAIL_5V | AMUSANT_LEASE_AUDIO_EXCL));
    deliver_nec(&r, &k_frame);
    CHECK(poll(&r, &res) == AMUSANT_OK && !res.ext);
    CHECK(r.hw.rail_claims == 2 && r.hw.rail_releases == 2 && r.hw.builtin_opens == 1 && r.hw.ext_opens == 0);
    CHECK(r.hw.builtin_summaries == 1 && r.hw.ext_summaries == 0);
    CHECK(r.hw.pins.n == 0 && r.hw.pins.g10 == PIN_UNCONFIGURED); /* neither touched G10 */
    CHECK(amusant_lease_held(&r.leases) == 0 && !r.hw.rail_on);
}

/* ------------------------------------------------------------------ broker */

typedef struct {
    int replies;
    amusant_reply_t last;
} sink_t;
static void on_reply(void *ctx, const amusant_reply_t *rep)
{
    sink_t *s = ctx;
    s->replies++;
    s->last = *rep;
}

static void test_broker_admits_the_external_learn_for_local_sources_only(void)
{
    CHECK((int)AMUSANT_ACT_IR_LEARN_EXT < (int)AMUSANT_ACT_COUNT_);
    rig_t r;
    amusant_broker_t b;
    sink_t sink = {0};
    rig_init(&r, true, true);
    amusant_broker_init(&b, (amusant_lock_port_t){lk_lock, lk_unlock, NULL}, &r.ir, (amusant_record_port_t){NULL, NULL},
                        (amusant_broker_policy_t){.remote_enabled = true}); /* Muse opted in */
    amusant_request_t q;
    memset(&q, 0, sizeof(q));
    q.id = 1;
    q.kind = AMUSANT_ACT_IR_LEARN_EXT;
    q.expires_ms = r.hw.now + 5000;
    q.done = on_reply;
    q.done_ctx = &sink;
    q.arg.learn.timeout_ms = 5000;
    /* no remote or rule request can start it, whatever the opt-in and the session */
    q.source = AMUSANT_SRC_MUSE;
    q.session_gen = b.session_gen;
    CHECK(amusant_broker_submit(&b, &q) == AMUSANT_DENIED);
    q.source = AMUSANT_SRC_LOCAL_RULE;
    CHECK(amusant_broker_submit(&b, &q) == AMUSANT_DENIED);
    q.source = AMUSANT_SRC_LOCAL_UI;
    q.arg.learn.timeout_ms = AMUSANT_IR_LEARN_TIMEOUT_MIN_MS - 1;
    CHECK(amusant_broker_submit(&b, &q) == AMUSANT_INVALID);
    q.arg.learn.timeout_ms = AMUSANT_IR_LEARN_TIMEOUT_MAX_MS + 1;
    CHECK(amusant_broker_submit(&b, &q) == AMUSANT_INVALID);
    CHECK(b.count == 0 && r.hw.pins.n == 0 && r.hw.rail_claims == 0 && r.hw.audio_begins == 0);
    /* the local UI: learn, decode, reply */
    q.arg.learn.timeout_ms = 5000;
    CHECK(amusant_broker_submit(&b, &q) == AMUSANT_PENDING);
    uint32_t wait = 0;
    CHECK(amusant_broker_step(&b, &wait) && wait > 0 && sink.replies == 0);
    CHECK(r.hw.pins.g10 == PIN_RMT_INPUT && r.hw.rail_claims == 0);
    deliver_nec(&r, &k_frame);
    CHECK(!amusant_broker_step(&b, &wait) && sink.replies == 1);
    CHECK(sink.last.kind == AMUSANT_ACT_IR_LEARN_EXT && sink.last.status == AMUSANT_OK && sink.last.source == AMUSANT_SRC_LOCAL_UI);
    CHECK(sink.last.frame.address == k_frame.address && sink.last.frame.command == k_frame.command);
    assert_ext_clean(&r);
    /* the wired bench: cancel ends it and releases the pin */
    sink.replies = 0;
    q.id = 2;
    q.source = AMUSANT_SRC_BENCH;
    q.expires_ms = r.hw.now + 5000;
    CHECK(amusant_broker_submit(&b, &q) == AMUSANT_PENDING);
    CHECK(amusant_broker_step(&b, &wait) && r.hw.pins.g10 == PIN_RMT_INPUT);
    CHECK(amusant_broker_cancel(&b, 2) == AMUSANT_OK);
    CHECK(!amusant_broker_step(&b, &wait) && sink.replies == 1 && sink.last.status == AMUSANT_CANCELLED);
    assert_ext_clean(&r);
    /* a long frame comes back as unsupported */
    sink.replies = 0;
    q.id = 3;
    q.expires_ms = r.hw.now + 5000;
    CHECK(amusant_broker_submit(&b, &q) == AMUSANT_PENDING);
    CHECK(amusant_broker_step(&b, &wait));
    deliver_pairs(&r, AMUSANT_IR_RX_MAX_WORDS, 3400);
    CHECK(!amusant_broker_step(&b, &wait) && sink.replies == 1 && sink.last.status == AMUSANT_UNSUPPORTED);
    assert_ext_clean(&r);
    /* the broker's own learn is untouched: the built-in receiver still needs the rail and never the pin */
    const int ops_before = r.hw.pins.n;
    sink.replies = 0;
    q.id = 4;
    q.kind = AMUSANT_ACT_IR_LEARN;
    q.expires_ms = r.hw.now + 5000;
    CHECK(amusant_broker_submit(&b, &q) == AMUSANT_PENDING);
    CHECK(amusant_broker_step(&b, &wait) && r.hw.rail_claims == 1 && r.hw.pins.n == ops_before);
    amusant_broker_cancel(&b, 4);
    CHECK(!amusant_broker_step(&b, &wait) && sink.last.kind == AMUSANT_ACT_IR_LEARN && r.hw.pins.n == ops_before);
}

int main(void)
{
    test_pin_layer_unit();
    test_four_gate_combinations();
    test_ext_nec_learn_success();
    test_rejects_then_success_and_the_bound();
    test_exit_paths_release_the_pin();
    test_long_frame_is_unsupported();
    test_refusals_touch_no_pin();
    test_send_and_builtin_learn_leave_g10_alone();
    test_broker_admits_the_external_learn_for_local_sources_only();
    printf("amusant_ir_ext_rx_test: %d checks, %d failure(s)\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}

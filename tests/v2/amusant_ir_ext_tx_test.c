/*
 * Host tests for the external IR emitters on Grove G9 (CONFIG_AMUSANT_IR_EXT_TX, task 21; requirements 4.9 to 4.13, design.md
 * sections 8.4, 8.5, 8.9, 8.10 and 8.11; docs/v2/ir-ext-tx.md): the pin layer and the send-time sampler
 * (amusant_ir_ext_tx.c), the send-and-capture comparator (amusant_ir_sendcap.c), the send-and-capture step of the IR service
 * (amusant_ir.c) and its broker action (amusant_broker.c).
 * Build and run: python tests/v2/run_host_c_tests.py (compiled with the TX, RX and presets gates on).
 *
 * The code under test is the real code. Only the hardware is faked. The fake port mirrors what amusant_ir_esp.c does at each
 * port call (the order is also checked against that file by tests/v2/test_v2_tooling.py): it records the pin number and the
 * kind of every pin call (a call for a pin other than G9 is a violation), models the signal routing of the built-in pad and of
 * G9 so that "every send drives both outputs" is a property of the routing at the moment of the transmission, and keeps a fake
 * clock, a fake PMIC and a fake second holder of the board lock for the sampler. Nothing here touches hardware.
 */
#include "amusant_broker.h"
#include "amusant_ir.h"
#include "amusant_ir_ext_rx.h"
#include "amusant_ir_ext_tx.h"
#include "amusant_ir_long.h"
#include "amusant_ir_sendcap.h"
#include "amusant_lease.h"
#include "amusant_nec.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#if !AMUSANT_IR_SENDCAP
#error "this test is built with both Grove gates on"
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

#define G9 AMUSANT_GROVE_G9_GPIO
#define G10 AMUSANT_GROVE_G10_GPIO
#define BUILTIN_PAD 46 /* the built-in LED pad: not a Grove pin; the gate only reads its route */

_Static_assert(AMUSANT_IR_EXT_TX_GPIO == AMUSANT_GROVE_G9_GPIO, "the emitter gate owns G9");
_Static_assert(AMUSANT_IR_EXT_TX_GPIO != AMUSANT_IR_EXT_RX_GPIO, "the two gates own different pins");
_Static_assert(AMUSANT_EXT_TX_SIG_MIN == 81 && AMUSANT_EXT_TX_SIG_MAX == 84, "RMT TX signals of the ESP32-S3");

/* ------------------------------------------------------------------ fake hardware */

typedef enum { EV_RX_OPEN, EV_RX_ARM, EV_RAIL_CLAIM, EV_TX_OPEN, EV_TX_SEND, EV_TX_CLOSE, EV_RAIL_RELEASE, EV_COLLECT, EV_RX_CLOSE } ev_t;
typedef enum { PIN_UNTOUCHED, PIN_OUTPUT_LOW, PIN_RMT_TX, PIN_G10_UNCONFIGURED, PIN_G10_RMT_INPUT } pin_state_t;
typedef enum { OP_LOW, OP_CONNECT, OP_G10_OPEN, OP_G10_CLOSE, OP_G10_RELEASE } op_kind_t;
typedef struct {
    op_kind_t kind;
    int pin;
    int sig;
} pin_op_t;

typedef struct {
    int64_t clk;                /* microseconds */
    /* pins */
    pin_op_t ops[96];
    int n_ops, violations;
    pin_state_t g9, g10;
    int g9_sig;                 /* the signal routed to G9 (0: plain GPIO) */
    int builtin_sig;            /* the signal routed to the built-in pad (0: none) */
    int next_chan_sig;          /* what the RMT driver routes at channel creation (81..84; a bad value for the read-back test) */
    bool fail_low, fail_low_after_n; int low_calls, fail_low_from; /* pin_low failures */
    bool fail_connect, fail_signal_read, fail_chan, fail_enable;
    /* transmission */
    int tx_started;
    int sig_builtin_at_tx, sig_g9_at_tx;
    int64_t tx_end;             /* when the running transmission ends */
    int64_t tx_dur_nec, tx_dur_long;
    bool wait_err, never_done;
    /* sampler */
    int reads;
    int read_us;
    int32_t mv;
    bool read_fail;
    int64_t hold_start, hold_end; /* a second holder of the board lock */
    /* rail and service */
    int rail_claims, rail_releases, rail_release_ok, rail_denied_calls, fail_release_n, audio_begins, audio_ends;
    int64_t rail_on_us;
    bool fail_rail, fail_audio, rail_on, preempted;
    int reports;
    amusant_tx_report_t last_report;
    ev_t log[48];
    int n_log;
    /* receiver */
    int armed_before_rail; /* the external receiver was armed when the rail was claimed */
    bool ext_open, armed, have_cap;
    uint32_t cap[AMUSANT_IR_SENDCAP_RX_WORDS];
    size_t cap_n;
    int collects, sampling_calls_off, sampling_calls_on, rx_open_cap_calls, rx_open_cap_ok, rx_closes;
    bool fail_open_cap;
    bool corrupt_byte, corrupt_timing, drop_pair, no_capture, wrong_addr;
    amusant_nec_frame_t last_sent;
    uint16_t last_ref;
    bool last_long;
    amusant_ir_ext_tx_t xtx;
    amusant_ir_ext_tx_port_t xport;
    amusant_ir_ext_rx_t ext;
    amusant_lease_mgr_t *leases;
} hw_t;

static void logev(hw_t *h, ev_t e)
{
    if (h->n_log < 48) {
        h->log[h->n_log] = e;
    }
    h->n_log++;
}
static int count_ev(const hw_t *h, ev_t e)
{
    int c = 0;
    for (int i = 0; i < h->n_log && i < 48; i++) {
        c += h->log[i] == e;
    }
    return c;
}
static int index_ev(const hw_t *h, ev_t e)
{
    for (int i = 0; i < h->n_log && i < 48; i++) {
        if (h->log[i] == e) {
            return i;
        }
    }
    return -1;
}
static void rec(hw_t *h, op_kind_t kind, int pin, int sig, int owner_pin)
{
    if (h->n_ops < 96) {
        h->ops[h->n_ops] = (pin_op_t){kind, pin, sig};
    }
    h->n_ops++;
    if (pin != owner_pin) {
        h->violations++; /* a gate called a pin it does not own */
    }
}
static int count_op(const hw_t *h, op_kind_t kind, int pin)
{
    int c = 0;
    for (int i = 0; i < h->n_ops && i < 96; i++) {
        c += h->ops[i].kind == kind && h->ops[i].pin == pin;
    }
    return c;
}
static int ops_on(const hw_t *h, int pin)
{
    int c = 0;
    for (int i = 0; i < h->n_ops && i < 96; i++) {
        c += h->ops[i].pin == pin;
    }
    return c;
}

/* --- the emitter gate's port (amusant_ir_ext_tx_port_t) */
static amusant_status_t x_pin_low(void *c, int gpio)
{
    hw_t *h = c;
    rec(h, OP_LOW, gpio, 0, G9);
    h->low_calls++;
    if (h->fail_low || (h->fail_low_after_n && h->low_calls >= h->fail_low_from)) {
        return AMUSANT_IO_ERROR;
    }
    h->g9 = PIN_OUTPUT_LOW;
    h->g9_sig = 0;
    return AMUSANT_OK;
}
static amusant_status_t x_tx_signal(void *c, int *sig)
{
    hw_t *h = c; /* a read of the built-in pad's route: not a Grove pin, not recorded as a pin call */
    if (h->fail_signal_read) {
        return AMUSANT_IO_ERROR;
    }
    *sig = h->builtin_sig;
    return AMUSANT_OK;
}
static amusant_status_t x_pin_connect(void *c, int gpio, int sig)
{
    hw_t *h = c;
    rec(h, OP_CONNECT, gpio, sig, G9);
    if (h->fail_connect) {
        return AMUSANT_IO_ERROR;
    }
    h->g9 = PIN_RMT_TX;
    h->g9_sig = sig;
    return AMUSANT_OK;
}
static amusant_status_t x_read_vout5(void *c, uint32_t wait_ms, int32_t *mv)
{
    hw_t *h = c;
    h->reads++;
    if (h->read_fail) {
        h->clk += 400;
        return AMUSANT_IO_ERROR;
    }
    if (h->clk >= h->hold_start && h->clk < h->hold_end) { /* the lock is held by someone else */
        int64_t left = h->hold_end - h->clk;
        if (left > (int64_t)wait_ms * 1000) {
            h->clk += (int64_t)wait_ms * 1000; /* waited the whole time, did not get it */
            return AMUSANT_TIMEOUT;
        }
        h->clk += left;
    }
    h->clk += h->read_us;
    *mv = h->mv;
    return AMUSANT_OK;
}
static int64_t x_now_us(void *c)
{
    return ((hw_t *)c)->clk;
}
static amusant_status_t x_wait_slice(void *c, uint32_t ms)
{
    hw_t *h = c;
    if (h->wait_err) {
        return AMUSANT_IO_ERROR;
    }
    int64_t want = h->clk + (int64_t)ms * 1000;
    if (!h->never_done && h->tx_end <= want) {
        if (h->tx_end > h->clk) {
            h->clk = h->tx_end;
        }
        return AMUSANT_OK;
    }
    h->clk = want;
    return AMUSANT_TIMEOUT;
}
static void x_delay_us(void *c, uint32_t us)
{
    ((hw_t *)c)->clk += us;
}

/* --- the G10 pin port of the receiver gate (a record only) */
static amusant_status_t g_open(void *c, int gpio)
{
    hw_t *h = c;
    rec(h, OP_G10_OPEN, gpio, 0, G10);
    h->g10 = PIN_G10_RMT_INPUT;
    return AMUSANT_OK;
}
static void g_close(void *c, int gpio)
{
    rec((hw_t *)c, OP_G10_CLOSE, gpio, 0, G10);
}
static void g_release(void *c, int gpio)
{
    hw_t *h = c;
    rec(h, OP_G10_RELEASE, gpio, 0, G10);
    h->g10 = PIN_G10_UNCONFIGURED;
}
static amusant_ir_ext_rx_port_t g_port(hw_t *h)
{
    return (amusant_ir_ext_rx_port_t){g_open, g_close, g_release, h};
}

/* --- the IR service port, as amusant_ir_esp.c wires it */
static amusant_status_t f_rail_claim(void *c)
{
    hw_t *h = c;
    logev(h, EV_RAIL_CLAIM);
    if (h->fail_rail) {
        h->rail_denied_calls++;
        return AMUSANT_UNAVAILABLE;
    }
    h->rail_claims++;
    h->rail_on = true;
    h->armed_before_rail += h->ext_open && h->armed;
    h->rail_on_us = h->clk;
    amusant_ir_ext_tx_claimed(&h->xtx, &h->xport, h->rail_on_us);
    return AMUSANT_OK;
}
static amusant_status_t f_rail_release(void *c)
{
    hw_t *h = c;
    logev(h, EV_RAIL_RELEASE);
    amusant_ir_ext_tx_release_begin(&h->xtx, &h->xport);
    h->rail_releases++;
    amusant_status_t st = AMUSANT_OK;
    if (h->fail_release_n > 0) {
        h->fail_release_n--;
        st = AMUSANT_IO_ERROR; /* the board keeps the claim */
    } else {
        h->rail_on = false;
        h->rail_release_ok++;
    }
    amusant_tx_report_t rep;
    if (amusant_ir_ext_tx_take_report(&h->xtx, &rep)) {
        h->reports++;
        h->last_report = rep;
    }
    return st;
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
static amusant_status_t f_rx_open_builtin(void *c)
{
    (void)c;
    return AMUSANT_OK;
}
static amusant_status_t f_rx_open_ext(void *c)
{
    hw_t *h = c;
    amusant_ir_ext_rx_port_t pp = g_port(h);
    amusant_status_t st = amusant_ir_ext_rx_open(&h->ext, &pp);
    h->ext_open = st == AMUSANT_OK;
    return st;
}
static amusant_status_t f_rx_open_cap(void *c)
{
    hw_t *h = c;
    h->rx_open_cap_calls++;
    logev(h, EV_RX_OPEN);
    if (h->fail_open_cap) {
        return AMUSANT_RESOURCE_LOW;
    }
    amusant_status_t st = f_rx_open_ext(c);
    if (st == AMUSANT_OK) {
        h->rx_open_cap_ok++;
    }
    return st;
}
static amusant_status_t f_rx_arm(void *c)
{
    hw_t *h = c;
    logev(h, EV_RX_ARM);
    h->armed = true;
    return AMUSANT_OK;
}
static amusant_status_t f_rx_take(void *c, const uint32_t **w, size_t *n)
{
    (void)c, (void)w, (void)n;
    return AMUSANT_PENDING;
}
static void f_rx_close(void *c)
{
    hw_t *h = c;
    logev(h, EV_RX_CLOSE);
    h->rx_closes++;
    h->armed = false;
    h->ext_open = false;
    amusant_ir_ext_rx_port_t pp = g_port(h);
    amusant_ir_ext_rx_close(&h->ext, &pp);
}
/* The settle of amusant_ir_esp.h (AMUSANT_IR_TX_SETTLE_MS) is the board's; the test uses the same 50 ms. */
#define AMUSANT_IR_TX_SETTLE_MS_FOR_TEST 50

static void f_tx_close(void *c)
{
    hw_t *h = c;
    logev(h, EV_TX_CLOSE);
    amusant_ir_ext_tx_close(&h->xtx, &h->xport); /* first: GPIO9 back to low before the channel goes */
    h->builtin_sig = 0; /* the channel is deleted: the pad is released */
}
static amusant_status_t f_tx_open(void *c)
{
    hw_t *h = c;
    logev(h, EV_TX_OPEN);
    if (h->xtx.smp.begun) {
        amusant_ir_ext_tx_settle(&h->xtx, &h->xport, h->rail_on_us + (int64_t)AMUSANT_IR_TX_SETTLE_MS_FOR_TEST * 1000);
    } else {
        h->xtx.send_active = true;
        h->clk += (int64_t)AMUSANT_IR_TX_SETTLE_MS_FOR_TEST * 1000;
    }
    if (h->fail_chan) {
        return AMUSANT_RESOURCE_LOW;
    }
    h->builtin_sig = h->next_chan_sig; /* rmt_new_tx_channel routes the pad */
    amusant_status_t st = amusant_ir_ext_tx_open(&h->xtx, &h->xport);
    if (st == AMUSANT_OK && h->fail_enable) {
        st = AMUSANT_IO_ERROR;
    }
    if (st != AMUSANT_OK) {
        f_tx_close(c); /* port_tx_open closes itself on a failed step */
    }
    return st;
}
static amusant_status_t transmit(hw_t *h, int64_t dur_us)
{
    logev(h, EV_TX_SEND);
    h->tx_started++;
    h->sig_builtin_at_tx = h->builtin_sig;
    h->sig_g9_at_tx = h->g9_sig;
    h->tx_end = h->clk + dur_us;
    amusant_status_t st = amusant_ir_ext_tx_wait_done(&h->xtx, &h->xport, 1000);
    return st;
}
static void make_capture(hw_t *h);
static amusant_status_t f_tx_send(void *c, const uint32_t *w, size_t n, uint32_t t)
{
    (void)w, (void)n, (void)t;
    hw_t *h = c;
    amusant_status_t st = transmit(h, h->tx_dur_nec);
    if (h->ext_open) {
        make_capture(h);
    }
    return st;
}
static amusant_status_t f_tx_send_long(void *c, uint16_t ref, uint32_t t)
{
    (void)t;
    hw_t *h = c;
    h->last_long = true;
    h->last_ref = ref;
    amusant_status_t st = transmit(h, h->tx_dur_long);
    if (h->ext_open) {
        make_capture(h);
    }
    return st;
}
static bool f_long_known(void *c, uint16_t ref)
{
    (void)c;
    return amusant_long_find(ref) != NULL;
}
static amusant_status_t f_rx_collect(void *c, uint32_t t, const uint32_t **w, size_t *n)
{
    (void)t;
    hw_t *h = c;
    logev(h, EV_COLLECT);
    h->collects++;
    if (!h->have_cap) {
        return AMUSANT_TIMEOUT;
    }
    *w = h->cap;
    *n = h->cap_n;
    return AMUSANT_OK;
}
static void f_tx_sampling(void *c, bool on)
{
    hw_t *h = c;
    if (on) {
        h->sampling_calls_on++;
    } else {
        h->sampling_calls_off++;
    }
    amusant_ir_ext_tx_set_sampling(&h->xtx, on);
}
static uint32_t f_now(void *c)
{
    return (uint32_t)(((hw_t *)c)->clk / 1000);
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

/* --- a perfect receiver: what the external module would capture of the frame that was sent (marks low, spaces high) */
static size_t build_cap_nec(const amusant_nec_frame_t *f, uint32_t *w)
{
    amusant_ir_pulse_t p[AMUSANT_NEC_FRAME_PAIRS];
    size_t n = amusant_nec_encode_pulses(f, p, AMUSANT_NEC_FRAME_PAIRS);
    for (size_t i = 0; i < n; i++) {
        w[i] = amusant_rmt_word(p[i].mark_us, false, p[i].space_us, true);
    }
    return n;
}
static size_t build_cap_long(const amusant_long_frame_t *f, uint32_t *w, size_t cap)
{
    const amusant_long_proto_t *p = amusant_long_proto(f->proto);
    size_t n = 0;
    w[n++] = amusant_rmt_word(p->hdr_mark_us, false, p->hdr_space_us, true);
    for (size_t b = 0; b < p->payload_len; b++) {
        for (unsigned bit = 0; bit < 8 && n < cap; bit++) {
            w[n++] = amusant_rmt_word(p->bit_mark_us, false, ((f->bytes[b] >> bit) & 1u) ? p->one_space_us : p->zero_space_us, true);
        }
    }
    w[n++] = amusant_rmt_word(p->stop_mark_us, false, 0, true); /* the receiver goes idle: space 0 ends the capture */
    return n;
}
static void make_capture(hw_t *h)
{
    h->have_cap = !h->no_capture;
    if (h->last_long) {
        h->cap_n = build_cap_long(amusant_long_find(h->last_ref), h->cap, AMUSANT_IR_SENDCAP_RX_WORDS);
    } else {
        amusant_nec_frame_t f = h->last_sent;
        if (h->wrong_addr) {
            f.address ^= 0x01u;
        }
        h->cap_n = build_cap_nec(&f, h->cap);
    }
    if (h->corrupt_byte && h->last_long && h->cap_n > 40) {
        /* byte 3, bit 2: a one-space where a zero was (or the reverse) */
        size_t i = 1 + 3 * 8 + 2;
        uint32_t w = h->cap[i];
        uint32_t sp = (w >> 16) & 0x7FFFu;
        h->cap[i] = amusant_rmt_word(w & 0x7FFFu, false, sp < 800 ? 1250 : 500, true);
    }
    if (h->corrupt_timing && h->cap_n > 3) {
        h->cap[2] = amusant_rmt_word((h->cap[2] & 0x7FFFu) + 250u, false, (h->cap[2] >> 16) & 0x7FFFu, true); /* 810 us: decodes as NEC (<=900), fails tol (560+150=710) */
    }
    if (h->drop_pair && h->cap_n > 5) {
        memmove(&h->cap[3], &h->cap[4], (h->cap_n - 4) * sizeof(uint32_t));
        h->cap_n--;
    }
}

typedef struct {
    hw_t hw;
    amusant_lease_mgr_t leases;
    amusant_ir_t ir;
    amusant_broker_t broker;
} rig_t;

static const amusant_nec_frame_t k_frame = {.address = 0x20, .command = 0x0F, .variant = AMUSANT_NEC_STANDARD};

static void rig_init(rig_t *r, bool with_cap)
{
    memset(r, 0, sizeof(*r));
    hw_t *h = &r->hw;
    h->leases = &r->leases;
    h->g10 = PIN_G10_UNCONFIGURED;
    h->read_us = 800;
    h->mv = 5000;
    h->next_chan_sig = 81;
    h->tx_dur_nec = 70000;
    h->tx_dur_long = 540000;
    h->hold_start = h->hold_end = 0;
    h->last_sent = k_frame;
    amusant_ir_ext_tx_init(&h->xtx);
    h->xport = (amusant_ir_ext_tx_port_t){x_pin_low, x_tx_signal, x_pin_connect, x_read_vout5, x_now_us, x_wait_slice, x_delay_us, h};
    amusant_lease_init(&r->leases, (amusant_lock_port_t){lk_lock, lk_unlock, NULL});
    amusant_ir_port_t p = {
        .rail_claim = f_rail_claim, .rail_release = f_rail_release, .audio_excl_begin = f_audio_begin, .audio_excl_end = f_audio_end,
        .audio_preempted = f_preempted, .rx_open = f_rx_open_builtin, .rx_arm = f_rx_arm, .rx_take = f_rx_take, .rx_close = f_rx_close,
        .tx_open = f_tx_open, .tx_send = f_tx_send, .tx_close = f_tx_close, .tx_send_long = f_tx_send_long, .tx_long_known = f_long_known,
        .rx_open_ext = f_rx_open_ext, .now_ms = f_now, .ctx = h,
    };
    if (with_cap) {
        p.rx_open_cap = f_rx_open_cap;
        p.rx_collect = f_rx_collect;
        p.tx_sampling = f_tx_sampling;
    }
    amusant_ir_init(&r->ir, &p, &r->leases, (amusant_ir_policy_t){.enabled = true, .rail_allowed = true, .rx_mark_level = false});
    CHECK(amusant_ir_ext_tx_boot(&h->xtx, &h->xport) == AMUSANT_OK); /* boot: G9 output-low */
}

/* After any transaction: everything released, G9 low, no violation, no G10 call except the receiver gate's own. */
static void assert_clean(rig_t *r)
{
    CHECK(amusant_ir_state(&r->ir) == AMUSANT_IR_OFF);
    CHECK(!amusant_ir_release_pending(&r->ir));
    CHECK(amusant_lease_held(&r->leases) == 0);
    CHECK(r->hw.g9 == PIN_OUTPUT_LOW && r->hw.g9_sig == 0);
    CHECK(r->hw.violations == 0);
    CHECK(r->hw.builtin_sig == 0);
    CHECK(!r->hw.xtx.connected);
    CHECK(r->hw.rail_claims == r->hw.rail_release_ok || r->hw.fail_release_n);
}

/* ------------------------------------------------------------------ sampler, pure */

static void test_sampler_math_and_thresholds(void)
{
    amusant_tx_sampler_t s;
    amusant_tx_report_t rep;
    /* rail on at 0; samples at 1, 11, 21 ms; off at 31 ms: gaps 1, 10, 10, 10 ms */
    amusant_tx_sampler_begin(&s, 0);
    amusant_tx_sampler_add(&s, 1000, 4900);
    amusant_tx_sampler_add(&s, 11000, 4800);
    amusant_tx_sampler_add(&s, 21000, 4950);
    amusant_tx_sampler_end(&s, 31000);
    amusant_tx_sampler_report(&s, true, &rep);
    CHECK(rep.valid && rep.sampling && rep.samples == 3 && rep.vout5_min_mv == 4800 && rep.gap_max_us == 10000);
    CHECK(rep.vout5_first_mv == 4900 && rep.vout5_max_mv == 4950 && rep.vout5_last_mv == 4950);
    CHECK(rep.pass && rep.fail == 0 && rep.gap_where == AMUSANT_TX_GAP_BETWEEN); /* the first of equal gaps keeps the label */
    /* the largest gap is rail-on to the first sample */
    amusant_tx_sampler_begin(&s, 0);
    amusant_tx_sampler_add(&s, 18000, 5000);
    amusant_tx_sampler_add(&s, 20000, 5000);
    amusant_tx_sampler_end(&s, 22000);
    amusant_tx_sampler_report(&s, true, &rep);
    CHECK(rep.gap_max_us == 18000 && rep.gap_where == AMUSANT_TX_GAP_ON_FIRST && rep.pass);
    /* the largest gap is the last sample to rail-off */
    amusant_tx_sampler_begin(&s, 0);
    amusant_tx_sampler_add(&s, 1000, 5000);
    amusant_tx_sampler_add(&s, 2000, 5000);
    amusant_tx_sampler_end(&s, 19000);
    amusant_tx_sampler_report(&s, true, &rep);
    CHECK(rep.gap_max_us == 17000 && rep.gap_where == AMUSANT_TX_GAP_LAST_OFF && rep.pass);
    /* 20 ms exactly passes, one microsecond more fails as a failed measurement (never a silent pass) */
    amusant_tx_sampler_begin(&s, 0);
    amusant_tx_sampler_add(&s, 1000, 5000);
    amusant_tx_sampler_end(&s, 21000);
    amusant_tx_sampler_report(&s, true, &rep);
    CHECK(rep.gap_max_us == 20000 && rep.pass);
    amusant_tx_sampler_begin(&s, 0);
    amusant_tx_sampler_add(&s, 1000, 5000);
    amusant_tx_sampler_end(&s, 21001);
    amusant_tx_sampler_report(&s, true, &rep);
    CHECK(rep.gap_max_us == 20001 && !rep.pass && (rep.fail & AMUSANT_TX_FAIL_GAP) && !(rep.fail & AMUSANT_TX_FAIL_VMIN));
    /* 4600 mV passes, 4599 mV fails */
    amusant_tx_sampler_begin(&s, 0);
    amusant_tx_sampler_add(&s, 1000, 4600);
    amusant_tx_sampler_end(&s, 2000);
    amusant_tx_sampler_report(&s, true, &rep);
    CHECK(rep.vout5_min_mv == 4600 && rep.pass);
    amusant_tx_sampler_begin(&s, 0);
    amusant_tx_sampler_add(&s, 1000, 4599);
    amusant_tx_sampler_end(&s, 2000);
    amusant_tx_sampler_report(&s, true, &rep);
    CHECK(!rep.pass && (rep.fail & AMUSANT_TX_FAIL_VMIN) && !(rep.fail & AMUSANT_TX_FAIL_GAP));
    /* a count of 0 is a failure, whatever the gap */
    amusant_tx_sampler_begin(&s, 0);
    amusant_tx_sampler_end(&s, 5000);
    amusant_tx_sampler_report(&s, true, &rep);
    CHECK(rep.samples == 0 && rep.vout5_min_mv == -1 && rep.vout5_first_mv == -1 && rep.vout5_max_mv == -1 && rep.vout5_last_mv == -1 &&
          !rep.pass && (rep.fail & AMUSANT_TX_FAIL_COUNT));
    /* a sampler that was not begun or already ended ignores samples */
    amusant_tx_sampler_t z;
    memset(&z, 0, sizeof(z));
    amusant_tx_sampler_add(&z, 1000, 5000);
    CHECK(z.samples == 0);
    amusant_tx_sampler_begin(&s, 0);
    amusant_tx_sampler_end(&s, 1000);
    amusant_tx_sampler_add(&s, 2000, 5000);
    amusant_tx_sampler_end(&s, 99000); /* a second end changes nothing */
    CHECK(s.samples == 0 && s.ended);
    /* the sampler off: no numbers and no pass */
    amusant_tx_sampler_report(&s, false, &rep);
    CHECK(rep.valid && !rep.sampling && !rep.pass && rep.samples == 0);
    char line[160];
    amusant_tx_report_format(&rep, line, sizeof(line));
    CHECK(strstr(line, "NOT MEASURED") != NULL);
    amusant_tx_sampler_begin(&s, 0);
    amusant_tx_sampler_add(&s, 1000, 4500);
    amusant_tx_sampler_end(&s, 30000);
    amusant_tx_sampler_report(&s, true, &rep);
    int n = amusant_tx_report_format(&rep, line, sizeof(line));
    CHECK(n > 0 && strstr(line, "result=FAIL:gap,vmin") != NULL && strstr(line, "samples=1") != NULL &&
          strstr(line, "first=4500 max=4500 last=4500") != NULL);
    /* stale pre-boost first sample followed by steady rail still reports FAIL:vmin (rule unchanged) and exposes first/max/last */
    amusant_tx_sampler_begin(&s, 0);
    amusant_tx_sampler_add(&s, 0, 916);
    amusant_tx_sampler_add(&s, 10000, 5120);
    amusant_tx_sampler_add(&s, 20000, 5130);
    amusant_tx_sampler_end(&s, 30000);
    amusant_tx_sampler_report(&s, true, &rep);
    CHECK(!rep.pass && (rep.fail & AMUSANT_TX_FAIL_VMIN) && rep.vout5_min_mv == 916 &&
          rep.vout5_first_mv == 916 && rep.vout5_max_mv == 5130 && rep.vout5_last_mv == 5130);
    amusant_tx_report_format(&rep, line, sizeof(line));
    CHECK(strstr(line, "vout5_min_mv=916 first=916 max=5130 last=5130") != NULL);
    char tiny[12];
    amusant_tx_report_format(&rep, tiny, sizeof(tiny));
    CHECK(strlen(tiny) < sizeof(tiny)); /* bounded */
}

/* ------------------------------------------------------------------ pin states */

static void test_boot_and_claim_drive_g9_low_and_nothing_else(void)
{
    rig_t r;
    rig_init(&r, false);
    CHECK(r.hw.g9 == PIN_OUTPUT_LOW && r.hw.n_ops == 1 && r.hw.ops[0].kind == OP_LOW && r.hw.ops[0].pin == G9);
    /* a denied rail makes no pin call */
    r.hw.fail_rail = true;
    int before = r.hw.n_ops;
    CHECK(amusant_ir_send(&r.ir, &k_frame, 0) == AMUSANT_UNAVAILABLE);
    CHECK(r.hw.n_ops == before && r.hw.reads == 0 && r.hw.tx_started == 0);
    r.hw.fail_rail = false;
    /* a busy IR service (a lease held) refuses before any call */
    CHECK(amusant_lease_try(&r.leases, AMUSANT_LEASE_IR_TX, AMUSANT_OWNER_IR));
    r.hw.clk += 5000000;
    CHECK(amusant_ir_send(&r.ir, &k_frame, 0) == AMUSANT_BUSY && r.hw.n_ops == before);
    amusant_lease_release(&r.leases, AMUSANT_LEASE_IR_TX, AMUSANT_OWNER_IR);
    /* a built-in-receiver learn claims the rail: G9 is driven low again, no connect, no send report */
    CHECK(amusant_ir_learn_begin(&r.ir, 1000) == AMUSANT_PENDING);
    CHECK(r.hw.g9 == PIN_OUTPUT_LOW && count_op(&r.hw, OP_LOW, G9) == 2 && count_op(&r.hw, OP_CONNECT, G9) == 0);
    amusant_ir_cancel(&r.ir);
    amusant_ir_learn_result_t res;
    CHECK(amusant_ir_learn_poll(&r.ir, &res) == AMUSANT_CANCELLED);
    CHECK(r.hw.g9 == PIN_OUTPUT_LOW && r.hw.reports == 0 && r.hw.tx_started == 0);
    assert_clean(&r);
    /* a learn preempted by audio ends the same way */
    r.hw.preempted = true;
    CHECK(amusant_ir_learn_begin(&r.ir, 1000) == AMUSANT_PENDING);
    CHECK(amusant_ir_learn_poll(&r.ir, &res) == AMUSANT_PREEMPTED);
    r.hw.preempted = false;
    CHECK(r.hw.g9 == PIN_OUTPUT_LOW && count_op(&r.hw, OP_LOW, G9) == 3);
    assert_clean(&r);
    /* the gate never touches G10 */
    CHECK(ops_on(&r.hw, G10) == 0 && r.hw.violations == 0);
}

static void test_boot_failure_fails_every_send_closed(void)
{
    rig_t r;
    memset(&r, 0, sizeof(r));
    rig_init(&r, false);
    /* a boot whose pin could not be configured: a fresh layer */
    amusant_ir_ext_tx_t x;
    amusant_ir_ext_tx_init(&x);
    r.hw.fail_low = true;
    CHECK(amusant_ir_ext_tx_boot(&x, &r.hw.xport) == AMUSANT_IO_ERROR && x.failed);
    r.hw.fail_low = false;
    r.hw.xtx = x; /* the rig's layer is the failed one */
    CHECK(amusant_ir_send(&r.ir, &k_frame, 0) == AMUSANT_IO_ERROR); /* fails closed before any transmission */
    CHECK(r.hw.tx_started == 0 && count_op(&r.hw, OP_CONNECT, G9) == 0);
    CHECK(r.hw.g9 == PIN_OUTPUT_LOW);
    CHECK(r.hw.rail_claims == r.hw.rail_releases && !r.hw.rail_on);
    assert_clean(&r);
}

/* ------------------------------------------------------------------ dual output */

static void assert_dual(const hw_t *h, int sends)
{
    CHECK(h->tx_started == sends);
    CHECK(h->sig_builtin_at_tx >= AMUSANT_EXT_TX_SIG_MIN && h->sig_builtin_at_tx <= AMUSANT_EXT_TX_SIG_MAX);
    CHECK(h->sig_g9_at_tx == h->sig_builtin_at_tx); /* the same signal on both pads, one transmission */
    CHECK(count_op(h, OP_CONNECT, G9) == sends);
}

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

static const amusant_nec_frame_t *record_resolve_frame;
static amusant_status_t resolve(void *ctx, const char *id, amusant_source_t source, amusant_nec_frame_t *out)
{
    (void)ctx;
    if (!strcmp(id, "ir1") && (source == AMUSANT_SRC_LOCAL_UI || source == AMUSANT_SRC_MUSE || source == AMUSANT_SRC_BENCH)) {
        *out = *record_resolve_frame;
        return AMUSANT_OK;
    }
    return AMUSANT_NOT_FOUND;
}

static void test_every_send_path_drives_both_outputs(void)
{
    rig_t r;
    rig_init(&r, false);
    /* a NEC record */
    CHECK(amusant_ir_send(&r.ir, &k_frame, 0) == AMUSANT_SENT);
    assert_dual(&r.hw, 1);
    CHECK(r.hw.g9 == PIN_OUTPUT_LOW);
    assert_clean(&r);
    /* a NEC record with repeats */
    CHECK(amusant_ir_send(&r.ir, &k_frame, 2) == AMUSANT_SENT);
    assert_dual(&r.hw, 2);
    assert_clean(&r);
    /* a built-in long frame (a preset) */
    amusant_nec_frame_t ac_on = amusant_frame_make_long_ref(AMUSANT_LONG_PROTO_HITACHI_AC344, 1);
    CHECK(amusant_ir_send(&r.ir, &ac_on, 0) == AMUSANT_SENT);
    assert_dual(&r.hw, 3);
    assert_clean(&r);
    /* through the broker: the local menu (a preset or a record), and an authorized Muse ir.send of a stored record */
    sink_t sink = {0};
    amusant_broker_init(&r.broker, (amusant_lock_port_t){lk_lock, lk_unlock, NULL}, &r.ir, (amusant_record_port_t){resolve, NULL},
                        (amusant_broker_policy_t){.remote_enabled = true});
    amusant_request_t q;
    memset(&q, 0, sizeof(q));
    q.kind = AMUSANT_ACT_IR_SEND;
    q.done = on_reply;
    q.done_ctx = &sink;
    strcpy(q.arg.send.record_id, "ir1");
    uint32_t wait = 0;
    amusant_nec_frame_t rec_ac = ac_on;
    const amusant_nec_frame_t *frames[3] = {&k_frame, &rec_ac, &k_frame};
    const amusant_source_t srcs[3] = {AMUSANT_SRC_LOCAL_UI, AMUSANT_SRC_LOCAL_UI, AMUSANT_SRC_MUSE};
    for (int i = 0; i < 3; i++) {
        record_resolve_frame = frames[i];
        r.hw.clk += 3000000; /* past the rate limit */
        q.id = (uint32_t)(10 + i);
        q.source = srcs[i];
        q.session_gen = r.broker.session_gen;
        q.expires_ms = f_now(&r.hw) + 5000;
        CHECK(amusant_broker_submit(&r.broker, &q) == AMUSANT_PENDING);
        amusant_broker_step(&r.broker, &wait);
        CHECK(sink.replies == i + 1 && sink.last.status == AMUSANT_SENT && sink.last.source == srcs[i]);
        assert_dual(&r.hw, 4 + i);
        assert_clean(&r);
    }
    /* one connect per send, one low per claim and one per close: G9 only, ever */
    CHECK(ops_on(&r.hw, G9) == r.hw.n_ops && r.hw.violations == 0);
}

static void test_bad_signal_index_refuses_before_transmitting(void)
{
    const int bad[] = {0, 80, 85, 256, -1, 41};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        rig_t r;
        rig_init(&r, false);
        r.hw.next_chan_sig = bad[i];
        CHECK(amusant_ir_send(&r.ir, &k_frame, 0) == AMUSANT_IO_ERROR);
        CHECK(r.hw.tx_started == 0 && count_op(&r.hw, OP_CONNECT, G9) == 0); /* nothing transmitted, nothing connected */
        CHECK(r.hw.rail_claims == 1 && r.hw.rail_releases == 1 && !r.hw.rail_on);
        CHECK(r.hw.reports == 1); /* a failed send is still reported (count and gaps of what was measured) */
        assert_clean(&r);
    }
    for (int sig = 81; sig <= 84; sig++) { /* every RMT TX signal is accepted */
        rig_t r;
        rig_init(&r, false);
        r.hw.next_chan_sig = sig;
        CHECK(amusant_ir_send(&r.ir, &k_frame, 0) == AMUSANT_SENT);
        CHECK(r.hw.sig_g9_at_tx == sig && r.hw.sig_builtin_at_tx == sig);
        assert_clean(&r);
    }
    /* the read itself fails; a connect that fails after the read */
    rig_t r;
    rig_init(&r, false);
    r.hw.fail_signal_read = true;
    CHECK(amusant_ir_send(&r.ir, &k_frame, 0) == AMUSANT_IO_ERROR && r.hw.tx_started == 0);
    assert_clean(&r);
    r.hw.fail_signal_read = false;
    r.hw.fail_connect = true;
    r.hw.clk += 3000000;
    CHECK(amusant_ir_send(&r.ir, &k_frame, 0) == AMUSANT_IO_ERROR && r.hw.tx_started == 0);
    CHECK(r.hw.g9 == PIN_OUTPUT_LOW); /* the half-made connect is undone by the close */
    CHECK(count_op(&r.hw, OP_LOW, G9) >= 4);
    assert_clean(&r);
}

static void test_every_exit_path_ends_with_g9_low(void)
{
    rig_t r;
    rig_init(&r, false);
    /* the channel cannot be created: no connect */
    r.hw.fail_chan = true;
    CHECK(amusant_ir_send(&r.ir, &k_frame, 0) == AMUSANT_RESOURCE_LOW && r.hw.tx_started == 0 && count_op(&r.hw, OP_CONNECT, G9) == 0);
    assert_clean(&r);
    r.hw.fail_chan = false;
    /* the channel enable fails after the connect */
    r.hw.fail_enable = true;
    CHECK(amusant_ir_send(&r.ir, &k_frame, 0) == AMUSANT_IO_ERROR && r.hw.tx_started == 0 && count_op(&r.hw, OP_CONNECT, G9) == 1);
    assert_clean(&r);
    r.hw.fail_enable = false;
    /* the transmission fails (driver error) */
    r.hw.wait_err = true;
    CHECK(amusant_ir_send(&r.ir, &k_frame, 0) == AMUSANT_IO_ERROR && r.hw.tx_started == 1);
    CHECK(r.hw.sig_builtin_at_tx >= AMUSANT_EXT_TX_SIG_MIN && r.hw.sig_builtin_at_tx <= AMUSANT_EXT_TX_SIG_MAX);
    CHECK(r.hw.sig_g9_at_tx == r.hw.sig_builtin_at_tx && count_op(&r.hw, OP_CONNECT, G9) == 2); /* 1 aborted + 1 sent */
    assert_clean(&r);
    r.hw.wait_err = false;
    /* the transmission does not finish: timeout */
    r.hw.never_done = true;
    int64_t t0 = r.hw.clk;
    CHECK(amusant_ir_send(&r.ir, &k_frame, 0) == AMUSANT_TIMEOUT);
    CHECK(r.hw.clk - t0 >= (int64_t)AMUSANT_IR_TX_TIMEOUT_MS * 1000);
    assert_clean(&r);
    r.hw.never_done = false;
    /* the rail release fails: the claim is kept, G9 stays low, the retry releases it and the report is made once */
    r.hw.fail_release_n = 1;
    int reports = r.hw.reports;
    CHECK(amusant_ir_send(&r.ir, &k_frame, 0) == AMUSANT_SENT);
    CHECK(amusant_ir_release_pending(&r.ir) && r.hw.rail_on && r.hw.g9 == PIN_OUTPUT_LOW && !r.hw.xtx.connected);
    CHECK(r.hw.reports == reports + 1);
    CHECK(amusant_ir_retry_release(&r.ir) == AMUSANT_OK && !r.hw.rail_on);
    CHECK(r.hw.reports == reports + 1); /* the retry made no second report */
    CHECK(r.hw.g9 == PIN_OUTPUT_LOW && r.hw.violations == 0);
    /* a pin that cannot be driven low at close: the gate marks itself failed and the next send fails closed */
    r.hw.clk += 3000000;
    r.hw.fail_low_after_n = true;
    r.hw.fail_low_from = r.hw.low_calls + 2; /* the claim's low works, the close's does not */
    CHECK(amusant_ir_send(&r.ir, &k_frame, 0) == AMUSANT_SENT);
    CHECK(r.hw.xtx.failed);
    r.hw.fail_low_after_n = false;
    r.hw.clk += 3000000;
    int started = r.hw.tx_started;
    CHECK(amusant_ir_send(&r.ir, &k_frame, 0) == AMUSANT_IO_ERROR && r.hw.tx_started == started);
}

/* ------------------------------------------------------------------ sampling in the send paths */

static void test_sampling_schedule_and_gaps_in_every_path(void)
{
    rig_t r;
    rig_init(&r, false);
    CHECK(amusant_ir_send(&r.ir, &k_frame, 0) == AMUSANT_SENT);
    CHECK(r.hw.reports == 1);
    amusant_tx_report_t rep = r.hw.last_report;
    /* 50 ms settle in 10 ms slices, then a 70 ms frame in 10 ms slices: about one sample per 10.8 ms from the claim to the release */
    CHECK(rep.valid && rep.sampling && rep.samples >= 12 && rep.samples <= 16);
    CHECK(rep.vout5_min_mv == 5000 && rep.pass && rep.gap_max_us >= 10000 && rep.gap_max_us <= 12000);
    CHECK(rep.failed_reads == 0);
    CHECK(r.hw.reads == (int)rep.samples);
    /* the first sample is taken right after the claim: rail-on to first sample is one read */
    amusant_tx_sampler_t first = r.hw.xtx.smp;
    CHECK(first.begun && first.ended);
    /* the long frame: 540 ms, so about 55 samples; the largest gap stays under 20 ms */
    amusant_nec_frame_t ac = amusant_frame_make_long_ref(AMUSANT_LONG_PROTO_HITACHI_AC344, 1);
    r.hw.clk += 3000000;
    CHECK(amusant_ir_send(&r.ir, &ac, 0) == AMUSANT_SENT);
    rep = r.hw.last_report;
    CHECK(rep.samples >= 55 && rep.samples <= 70 && rep.pass && rep.gap_max_us <= AMUSANT_TX_SAMPLE_GAP_MAX_US);
    /* the sampler's last sample is taken after the transmission is done and before the release call */
    CHECK(index_ev(&r.hw, EV_TX_SEND) < index_ev(&r.hw, EV_TX_CLOSE) && index_ev(&r.hw, EV_TX_CLOSE) < index_ev(&r.hw, EV_RAIL_RELEASE));
    assert_clean(&r);
    /* a second holder of the board lock for 4 ms (a PMIC write): still within the budget (10 + 4 + 0.8 ms) */
    r.hw.clk += 3000000;
    r.hw.hold_start = r.hw.clk + 60000;
    r.hw.hold_end = r.hw.hold_start + 4000;
    CHECK(amusant_ir_send(&r.ir, &k_frame, 0) == AMUSANT_SENT);
    rep = r.hw.last_report;
    CHECK(rep.pass && rep.gap_max_us > 11000 && rep.gap_max_us <= AMUSANT_TX_SAMPLE_GAP_MAX_US);
    /* a holder for 15 ms: the 5 ms wait times out, the gap exceeds 20 ms, the send is a failed measurement, sent unchanged */
    r.hw.clk += 3000000;
    r.hw.hold_start = r.hw.clk + 60000;
    r.hw.hold_end = r.hw.hold_start + 15000;
    CHECK(amusant_ir_send(&r.ir, &k_frame, 0) == AMUSANT_SENT);
    rep = r.hw.last_report;
    CHECK(!rep.pass && (rep.fail & AMUSANT_TX_FAIL_GAP) && rep.gap_max_us > AMUSANT_TX_SAMPLE_GAP_MAX_US && rep.failed_reads >= 1);
    CHECK(rep.samples > 0 && rep.vout5_min_mv == 5000);
    r.hw.hold_start = r.hw.hold_end = 0;
    /* a sag under 4.6 V is reported and fails, the send is still sent */
    r.hw.clk += 3000000;
    r.hw.mv = 4400;
    CHECK(amusant_ir_send(&r.ir, &k_frame, 0) == AMUSANT_SENT);
    rep = r.hw.last_report;
    CHECK(!rep.pass && (rep.fail & AMUSANT_TX_FAIL_VMIN) && rep.vout5_min_mv == 4400 && !(rep.fail & AMUSANT_TX_FAIL_GAP));
    r.hw.mv = 5000;
    /* every read fails: no sample, a count of 0 fails the measurement, and the send is still sent */
    r.hw.clk += 3000000;
    r.hw.read_fail = true;
    CHECK(amusant_ir_send(&r.ir, &k_frame, 0) == AMUSANT_SENT);
    rep = r.hw.last_report;
    CHECK(rep.samples == 0 && !rep.pass && (rep.fail & AMUSANT_TX_FAIL_COUNT) && rep.failed_reads > 0);
    r.hw.read_fail = false;
    assert_clean(&r);
}

static void test_no_sample_without_a_claim_or_after_the_release(void)
{
    rig_t r;
    rig_init(&r, false);
    /* a wait without a claim: the layer takes no sample */
    r.hw.tx_end = r.hw.clk + 30000;
    CHECK(amusant_ir_ext_tx_wait_done(&r.hw.xtx, &r.hw.xport, 1000) == AMUSANT_OK);
    CHECK(r.hw.reads == 0);
    /* after the release was begun, nothing is sampled any more */
    amusant_ir_ext_tx_claimed(&r.hw.xtx, &r.hw.xport, r.hw.clk);
    CHECK(r.hw.reads == 1);
    r.hw.xtx.send_active = true;
    amusant_ir_ext_tx_release_begin(&r.hw.xtx, &r.hw.xport);
    int reads = r.hw.reads;
    r.hw.tx_end = r.hw.clk + 30000;
    CHECK(amusant_ir_ext_tx_wait_done(&r.hw.xtx, &r.hw.xport, 1000) == AMUSANT_OK);
    CHECK(r.hw.reads == reads);
    amusant_tx_report_t rep;
    CHECK(amusant_ir_ext_tx_take_report(&r.hw.xtx, &rep) && rep.samples == 1 && !amusant_ir_ext_tx_take_report(&r.hw.xtx, &rep));
    /* a learn has no report */
    amusant_ir_ext_tx_claimed(&r.hw.xtx, &r.hw.xport, r.hw.clk);
    amusant_ir_ext_tx_release_begin(&r.hw.xtx, &r.hw.xport);
    CHECK(!amusant_ir_ext_tx_take_report(&r.hw.xtx, &rep));
}

/* ------------------------------------------------------------------ the comparator */

static void test_tolerance_rule(void)
{
    CHECK(amusant_sendcap_tol_us(560) == 150);   /* 20 % is 112 us: the 150 us floor wins */
    CHECK(amusant_sendcap_tol_us(400) == 150);
    CHECK(amusant_sendcap_tol_us(750) == 150);   /* 150 us exactly */
    CHECK(amusant_sendcap_tol_us(1250) == 250);
    CHECK(amusant_sendcap_tol_us(1690) == 338);
    CHECK(amusant_sendcap_tol_us(9000) == 1800);
    CHECK(amusant_sendcap_tol_us(3300) == 660);
}

static void test_comparator_nec(void)
{
    uint32_t w[AMUSANT_IR_SENDCAP_RX_WORDS];
    amusant_sendcap_result_t res;
    size_t n = build_cap_nec(&k_frame, w);
    amusant_sendcap_compare_nec(w, n, false, &k_frame, &res);
    CHECK(res.pass && res.mismatch == AMUSANT_SENDCAP_OK && res.pairs == 34 && res.expect_pairs == 34 && res.timing_fails == 0);
    CHECK(res.tag_sent != 0 && res.tag_sent == res.tag_cap && res.worst_dev_us == 0);
    CHECK(res.hdr_mark_us == 9000 && res.hdr_space_us == 4500);
    /* a real receiver: marks a little long, spaces a little short, still inside the tolerance */
    for (size_t i = 0; i < n; i++) {
        uint32_t m = (w[i] & 0x7FFFu) + 70u, sp = (w[i] >> 16) & 0x7FFFu;
        w[i] = amusant_rmt_word(m, false, sp ? sp - 60u : 0, true);
    }
    amusant_sendcap_compare_nec(w, n, false, &k_frame, &res);
    CHECK(res.pass && res.worst_dev_us != 0);
    /* a different address and a different command */
    n = build_cap_nec(&k_frame, w);
    amusant_nec_frame_t other = k_frame;
    other.address = 0x21;
    amusant_sendcap_compare_nec(w, n, false, &other, &res);
    CHECK(!res.pass && res.mismatch == AMUSANT_SENDCAP_ADDRESS && res.tag_sent != res.tag_cap);
    other = k_frame;
    other.command = 0x10;
    amusant_sendcap_compare_nec(w, n, false, &other, &res);
    CHECK(!res.pass && res.mismatch == AMUSANT_SENDCAP_COMMAND);
    /* timing: the header mark 7000 us decodes as NEC but is 2000 us off (tolerance 1800) */
    w[0] = amusant_rmt_word(7000, false, 4500, true);
    amusant_sendcap_compare_nec(w, n, false, &k_frame, &res);
    CHECK(!res.pass && res.mismatch == AMUSANT_SENDCAP_TIMING && res.index == 0 && res.elem == AMUSANT_SENDCAP_E_HDR_MARK);
    CHECK(res.measured_us == 7000 && res.nominal_us == 9000 && res.tol_us == 1800 && res.timing_fails == 1);
    /* the edge: 560 + 150 passes, 560 + 151 fails (a data mark) */
    n = build_cap_nec(&k_frame, w);
    w[5] = amusant_rmt_word(710, false, (w[5] >> 16) & 0x7FFFu, true);
    amusant_sendcap_compare_nec(w, n, false, &k_frame, &res);
    CHECK(res.pass);
    w[5] = amusant_rmt_word(711, false, (w[5] >> 16) & 0x7FFFu, true);
    amusant_sendcap_compare_nec(w, n, false, &k_frame, &res);
    CHECK(!res.pass && res.mismatch == AMUSANT_SENDCAP_TIMING && res.index == 5 && res.elem == AMUSANT_SENDCAP_E_BIT_MARK);
    /* the stop mark is compared, the idle after it is not */
    n = build_cap_nec(&k_frame, w);
    w[33] = amusant_rmt_word(900, false, 0, true);
    amusant_sendcap_compare_nec(w, n, false, &k_frame, &res);
    CHECK(!res.pass && res.elem == AMUSANT_SENDCAP_E_STOP_MARK);
    /* wrong length, no capture, wrong polarity */
    n = build_cap_nec(&k_frame, w);
    amusant_sendcap_compare_nec(w, n - 1, false, &k_frame, &res);
    CHECK(!res.pass && res.mismatch == AMUSANT_SENDCAP_LENGTH && res.pairs == 33 && res.expect_pairs == 34);
    amusant_sendcap_compare_nec(NULL, 0, false, &k_frame, &res);
    CHECK(!res.pass && res.mismatch == AMUSANT_SENDCAP_NO_CAPTURE);
    amusant_sendcap_compare_nec(w, 0, false, &k_frame, &res);
    CHECK(!res.pass && res.mismatch == AMUSANT_SENDCAP_NO_CAPTURE);
    amusant_sendcap_compare_nec(w, n, true, &k_frame, &res); /* marks read as high: wrong polarity */
    CHECK(!res.pass && res.mismatch == AMUSANT_SENDCAP_BAD_LEVEL);
    amusant_sendcap_compare_nec(w, n, false, NULL, &res);
    CHECK(!res.pass && res.mismatch == AMUSANT_SENDCAP_UNSUPPORTED);
    /* an AC344 frame is not a NEC frame: the length differs */
    uint32_t big[AMUSANT_IR_SENDCAP_RX_WORDS];
    size_t bn = build_cap_long(amusant_long_find(amusant_frame_make_long_ref(AMUSANT_LONG_PROTO_HITACHI_AC344, 1).address), big,
                               AMUSANT_IR_SENDCAP_RX_WORDS);
    amusant_sendcap_compare_nec(big, bn, false, &k_frame, &res);
    CHECK(!res.pass && res.mismatch == AMUSANT_SENDCAP_LENGTH && res.pairs == 346);
    /* the text is bounded and names the first mismatch, never an address or command */
    char line[400];
    n = build_cap_nec(&k_frame, w);
    w[0] = amusant_rmt_word(7000, false, 4500, true);
    amusant_sendcap_compare_nec(w, n, false, &k_frame, &res);
    int len = amusant_sendcap_format(&res, line, sizeof(line));
    CHECK(len > 0 && strstr(line, "verdict=FAIL") && strstr(line, "first=timing[pair 0 hdr_mark") && strstr(line, "tag_sent="));
    CHECK(strstr(line, "0x20") == NULL && strstr(line, "address=") == NULL);
    char small[20];
    amusant_sendcap_format(&res, small, sizeof(small));
    CHECK(strlen(small) < sizeof(small));
    amusant_sendcap_format_raw(&res, small, sizeof(small));
    CHECK(strlen(small) < sizeof(small));
}

static void test_comparator_ac344(void)
{
    const amusant_nec_frame_t ref = amusant_frame_make_long_ref(AMUSANT_LONG_PROTO_HITACHI_AC344, 1);
    const amusant_long_frame_t *lf = amusant_long_find(ref.address);
    CHECK(lf != NULL);
    uint32_t w[AMUSANT_IR_SENDCAP_RX_WORDS];
    amusant_sendcap_result_t res;
    size_t n = build_cap_long(lf, w, AMUSANT_IR_SENDCAP_RX_WORDS);
    CHECK(n == 346 && n < AMUSANT_IR_SENDCAP_RX_WORDS);
    amusant_sendcap_compare_long(w, n, false, lf, &res);
    CHECK(res.pass && res.proto == AMUSANT_LONG_PROTO_HITACHI_AC344 && res.pairs == 346 && res.expect_pairs == 346);
    CHECK(res.timing_fails == 0 && res.hdr_mark_us == 3300 && res.hdr_space_us == 1700);
    CHECK(res.zero_min_us == 500 && res.one_min_us == 1250 && res.mark_min_us == 400);
    amusant_sendcap_compare(w, n, false, &ref, &res); /* through the reference */
    CHECK(res.pass);
    /* the OFF frame differs from the ON frame in exactly bytes 27 and 28 */
    const amusant_long_frame_t *off = amusant_long_find(amusant_frame_make_long_ref(AMUSANT_LONG_PROTO_HITACHI_AC344, 2).address);
    amusant_sendcap_compare_long(w, n, false, off, &res);
    CHECK(!res.pass && res.mismatch == AMUSANT_SENDCAP_BYTE && res.index == 27 && res.expect_byte == off->bytes[27] && res.got_byte == lf->bytes[27]);
    /* one bit flipped: byte 3, bit 2, LSB first */
    uint32_t keep = w[1 + 3 * 8 + 2];
    uint32_t sp = (keep >> 16) & 0x7FFFu;
    w[1 + 3 * 8 + 2] = amusant_rmt_word(keep & 0x7FFFu, false, sp < 800 ? 1250 : 500, true);
    amusant_sendcap_compare_long(w, n, false, lf, &res);
    CHECK(!res.pass && res.mismatch == AMUSANT_SENDCAP_BYTE && res.index == 3 && (res.expect_byte ^ res.got_byte) == 0x04);
    w[1 + 3 * 8 + 2] = keep;
    /* timing out of tolerance, data intact: a bit mark of 700 us (400 + 300, tolerance 150) */
    w[10] = amusant_rmt_word(700, false, (w[10] >> 16) & 0x7FFFu, true);
    amusant_sendcap_compare_long(w, n, false, lf, &res);
    CHECK(!res.pass && res.mismatch == AMUSANT_SENDCAP_TIMING && res.index == 10 && res.elem == AMUSANT_SENDCAP_E_BIT_MARK);
    CHECK(res.measured_us == 700 && res.nominal_us == 400 && res.tol_us == 150 && res.expect_byte == 0);
    w[10] = amusant_rmt_word(550, false, (w[10] >> 16) & 0x7FFFu, true); /* 400 + 150: the edge passes */
    amusant_sendcap_compare_long(w, n, false, lf, &res);
    CHECK(res.pass);
    /* header space 1700 +/- 340: 2041 fails, 2040 passes */
    w[0] = amusant_rmt_word(3300, false, 2041, true);
    amusant_sendcap_compare_long(w, n, false, lf, &res);
    CHECK(!res.pass && res.mismatch == AMUSANT_SENDCAP_TIMING && res.elem == AMUSANT_SENDCAP_E_HDR_SPACE);
    w[0] = amusant_rmt_word(3300, false, 2040, true);
    amusant_sendcap_compare_long(w, n, false, lf, &res);
    CHECK(res.pass);
    w[0] = amusant_rmt_word(3300, false, 1700, true);
    /* a pair lost, no capture */
    amusant_sendcap_compare_long(w, n - 1, false, lf, &res);
    CHECK(!res.pass && res.mismatch == AMUSANT_SENDCAP_LENGTH && res.pairs == 345 && res.expect_pairs == 346);
    amusant_sendcap_compare_long(w, 0, false, lf, &res);
    CHECK(!res.pass && res.mismatch == AMUSANT_SENDCAP_NO_CAPTURE);
    amusant_sendcap_compare_long(w, n, false, NULL, &res);
    CHECK(!res.pass && res.mismatch == AMUSANT_SENDCAP_UNSUPPORTED);
    /* a long reference this image does not have */
    amusant_nec_frame_t unknown = amusant_frame_make_long_ref(AMUSANT_LONG_PROTO_HITACHI_AC344, 8);
    amusant_sendcap_compare(w, n, false, &unknown, &res);
    CHECK(!res.pass && res.mismatch == AMUSANT_SENDCAP_UNSUPPORTED);
    /* the text */
    char line[400];
    amusant_sendcap_compare_long(w, n, false, lf, &res);
    amusant_sendcap_format(&res, line, sizeof(line));
    CHECK(strstr(line, "AC344 verdict=PASS") && strstr(line, "pairs=346/346") && strstr(line, "gap=n/a"));
    amusant_sendcap_format_raw(&res, line, sizeof(line));
    CHECK(strstr(line, "first=[3300:1700,400:") && strstr(line, "symbols=346"));
}

/* ------------------------------------------------------------------ the send-and-capture step */

static void run_sendcap(rig_t *r, const amusant_nec_frame_t *f, bool sampling, amusant_status_t want, amusant_sendcap_result_t *res)
{
    r->hw.n_log = 0;
    r->hw.last_sent = *f;
    r->hw.last_long = false;
    CHECK(amusant_ir_sendcap(&r->ir, f, sampling, res) == want);
}

static void test_sendcap_nec_and_ac344(void)
{
    rig_t r;
    rig_init(&r, true);
    amusant_sendcap_result_t res;
    run_sendcap(&r, &k_frame, true, AMUSANT_SENT, &res);
    CHECK(res.pass && res.pairs == 34);
    /* the order: the receiver is opened and armed before the rail is claimed and before anything is sent */
    CHECK(index_ev(&r.hw, EV_RX_OPEN) < index_ev(&r.hw, EV_RX_ARM) && index_ev(&r.hw, EV_RX_ARM) < index_ev(&r.hw, EV_RAIL_CLAIM));
    CHECK(index_ev(&r.hw, EV_RAIL_CLAIM) < index_ev(&r.hw, EV_TX_OPEN) && index_ev(&r.hw, EV_TX_OPEN) < index_ev(&r.hw, EV_TX_SEND));
    /* the transmission is closed and the rail released BEFORE the wait for the capture */
    CHECK(index_ev(&r.hw, EV_TX_SEND) < index_ev(&r.hw, EV_TX_CLOSE) && index_ev(&r.hw, EV_TX_CLOSE) < index_ev(&r.hw, EV_RAIL_RELEASE));
    CHECK(index_ev(&r.hw, EV_RAIL_RELEASE) < index_ev(&r.hw, EV_COLLECT) && index_ev(&r.hw, EV_COLLECT) < index_ev(&r.hw, EV_RX_CLOSE));
    CHECK(r.hw.armed_before_rail == 1);
    /* G10 is an RMT input from before the send and unconfigured after; G9 carries the same signal as the LED during the send */
    CHECK(count_op(&r.hw, OP_G10_OPEN, G10) == 1 && count_op(&r.hw, OP_G10_RELEASE, G10) == 1 && r.hw.g10 == PIN_G10_UNCONFIGURED);
    assert_dual(&r.hw, 1);
    CHECK(r.hw.reports == 1 && r.hw.last_report.valid && r.hw.last_report.sampling && r.hw.last_report.pass);
    CHECK(r.hw.sampling_calls_off == 0);
    assert_clean(&r);
    CHECK(ops_on(&r.hw, G10) == 3 && ops_on(&r.hw, G9) == r.hw.n_ops - 3 && r.hw.violations == 0);
    /* the built-in AC344 frame */
    amusant_nec_frame_t ac = amusant_frame_make_long_ref(AMUSANT_LONG_PROTO_HITACHI_AC344, 1);
    run_sendcap(&r, &ac, true, AMUSANT_SENT, &res);
    CHECK(res.pass && res.pairs == 346 && res.proto == AMUSANT_LONG_PROTO_HITACHI_AC344);
    assert_dual(&r.hw, 2);
    assert_clean(&r);
    /* the sampler off for the transaction (design 8.10: the run is repeated once without it) */
    run_sendcap(&r, &k_frame, false, AMUSANT_SENT, &res);
    CHECK(res.pass && r.hw.sampling_calls_off == 1 && r.hw.sampling_calls_on == 1 && r.hw.xtx.sampling);
    CHECK(r.hw.last_report.valid && !r.hw.last_report.sampling && !r.hw.last_report.pass && r.hw.last_report.samples == 0);
    int reads = r.hw.reads;
    run_sendcap(&r, &k_frame, true, AMUSANT_SENT, &res); /* back on */
    CHECK(r.hw.reads > reads && r.hw.last_report.sampling && r.hw.last_report.samples > 0);
    assert_clean(&r);
}

static void test_sendcap_failures_and_refusals(void)
{
    rig_t r;
    rig_init(&r, true);
    amusant_sendcap_result_t res;
    /* a corrupted capture: the verdict is FAIL with the first mismatch, the send is still sent */
    amusant_nec_frame_t ac = amusant_frame_make_long_ref(AMUSANT_LONG_PROTO_HITACHI_AC344, 1);
    r.hw.corrupt_byte = true;
    run_sendcap(&r, &ac, true, AMUSANT_SENT, &res);
    CHECK(!res.pass && res.mismatch == AMUSANT_SENDCAP_BYTE && res.index == 3);
    r.hw.corrupt_byte = false;
    r.hw.clk += 3000000;
    r.hw.corrupt_timing = true;
    run_sendcap(&r, &k_frame, true, AMUSANT_SENT, &res);
    CHECK(!res.pass && res.mismatch == AMUSANT_SENDCAP_TIMING);
    r.hw.corrupt_timing = false;
    r.hw.wrong_addr = true;
    run_sendcap(&r, &k_frame, true, AMUSANT_SENT, &res);
    CHECK(!res.pass && res.mismatch == AMUSANT_SENDCAP_ADDRESS);
    r.hw.wrong_addr = false;
    r.hw.drop_pair = true;
    run_sendcap(&r, &k_frame, true, AMUSANT_SENT, &res);
    CHECK(!res.pass && res.mismatch == AMUSANT_SENDCAP_LENGTH);
    r.hw.drop_pair = false;
    r.hw.no_capture = true;
    run_sendcap(&r, &k_frame, true, AMUSANT_SENT, &res);
    CHECK(!res.pass && res.mismatch == AMUSANT_SENDCAP_NO_CAPTURE && r.hw.collects >= 1);
    r.hw.no_capture = false;
    assert_clean(&r);
    /* a failed send: its status, no comparison, everything released, G9 low, the sampler back on */
    r.hw.wait_err = true;
    run_sendcap(&r, &k_frame, false, AMUSANT_IO_ERROR, &res);
    CHECK(!res.pass && res.mismatch == AMUSANT_SENDCAP_NO_CAPTURE && r.hw.xtx.sampling);
    CHECK(count_ev(&r.hw, EV_COLLECT) == 0);
    r.hw.wait_err = false;
    assert_clean(&r);
    CHECK(r.hw.rx_closes == r.hw.rx_open_cap_calls);
    /* the receiver cannot be opened: refused before the rail, the TX channel and any G9 connect */
    int claims = r.hw.rail_claims, connects = count_op(&r.hw, OP_CONNECT, G9);
    r.hw.fail_open_cap = true;
    run_sendcap(&r, &k_frame, true, AMUSANT_RESOURCE_LOW, &res);
    CHECK(r.hw.rail_claims == claims && count_op(&r.hw, OP_CONNECT, G9) == connects && count_ev(&r.hw, EV_RAIL_CLAIM) == 0);
    r.hw.fail_open_cap = false;
    assert_clean(&r);
    /* the rail is denied: the receiver is closed again, nothing was sent */
    r.hw.fail_rail = true;
    run_sendcap(&r, &k_frame, true, AMUSANT_UNAVAILABLE, &res);
    CHECK(count_ev(&r.hw, EV_TX_OPEN) == 0 && r.hw.rx_closes == r.hw.rx_open_cap_ok && r.hw.g10 == PIN_G10_UNCONFIGURED);
    r.hw.fail_rail = false;
    assert_clean(&r);
    /* a bad signal index: nothing transmitted, the receiver closed */
    r.hw.next_chan_sig = 0;
    run_sendcap(&r, &k_frame, true, AMUSANT_IO_ERROR, &res);
    CHECK(r.hw.tx_started == 0 || count_ev(&r.hw, EV_TX_SEND) == 0);
    r.hw.next_chan_sig = 81;
    assert_clean(&r);
    /* a rail release that fails: the collect still happens and the common cleanup retries (the claim is kept) */
    r.hw.clk += 3000000;
    r.hw.fail_release_n = 1;
    run_sendcap(&r, &k_frame, true, AMUSANT_SENT, &res);
    CHECK(res.pass && count_ev(&r.hw, EV_RAIL_RELEASE) == 2 && !r.hw.rail_on && r.hw.reports >= 1);
    assert_clean(&r);
    /* an image without the hooks: unsupported before any admission */
    rig_t r2;
    rig_init(&r2, false);
    int n = r2.hw.n_ops;
    CHECK(amusant_ir_sendcap(&r2.ir, &k_frame, true, &res) == AMUSANT_UNSUPPORTED && r2.hw.n_ops == n && r2.hw.rail_claims == 0);
    /* an invalid frame is refused before any call */
    amusant_nec_frame_t bad = {.address = 0x1FF, .command = 1, .variant = AMUSANT_NEC_STANDARD};
    CHECK(amusant_ir_sendcap(&r.ir, &bad, true, &res) == AMUSANT_INVALID && r.hw.reads >= 0);
}

static void test_broker_admits_sendcap_for_the_bench_only(void)
{
    CHECK((int)AMUSANT_ACT_IR_SENDCAP < (int)AMUSANT_ACT_COUNT_);
    rig_t r;
    rig_init(&r, true);
    sink_t sink = {0};
    record_resolve_frame = &k_frame;
    amusant_broker_init(&r.broker, (amusant_lock_port_t){lk_lock, lk_unlock, NULL}, &r.ir, (amusant_record_port_t){resolve, NULL},
                        (amusant_broker_policy_t){.remote_enabled = true}); /* Muse opted in */
    amusant_request_t q;
    memset(&q, 0, sizeof(q));
    q.id = 1;
    q.kind = AMUSANT_ACT_IR_SENDCAP;
    q.done = on_reply;
    q.done_ctx = &sink;
    q.expires_ms = f_now(&r.hw) + 5000;
    strcpy(q.arg.send.record_id, "ir1");
    /* no menu, no Muse, no rule can start it, whatever the opt-in and the session */
    const amusant_source_t denied[] = {AMUSANT_SRC_MUSE, AMUSANT_SRC_LOCAL_UI, AMUSANT_SRC_LOCAL_RULE};
    for (size_t i = 0; i < sizeof(denied) / sizeof(denied[0]); i++) {
        q.source = denied[i];
        q.session_gen = r.broker.session_gen;
        CHECK(amusant_broker_submit(&r.broker, &q) == AMUSANT_DENIED);
    }
    CHECK(r.broker.count == 0 && r.hw.n_log == 0 && r.hw.rail_claims == 0);
    /* a malformed id is refused at admission */
    q.source = AMUSANT_SRC_BENCH;
    strcpy(q.arg.send.record_id, "ir 1;");
    CHECK(amusant_broker_submit(&r.broker, &q) == AMUSANT_INVALID);
    strcpy(q.arg.send.record_id, "ir1");
    /* the wired bench: send, capture, compare, reply with the result */
    uint32_t wait = 0;
    r.hw.last_sent = k_frame;
    CHECK(amusant_broker_submit(&r.broker, &q) == AMUSANT_PENDING);
    amusant_broker_step(&r.broker, &wait);
    CHECK(sink.replies == 1 && sink.last.kind == AMUSANT_ACT_IR_SENDCAP && sink.last.status == AMUSANT_SENT);
    CHECK(sink.last.sendcap.pass && sink.last.source == AMUSANT_SRC_BENCH && !sink.last.appliance_state_known);
    assert_dual(&r.hw, 1);
    assert_clean(&r);
    /* the rate limit applies, as for a send */
    q.id = 2;
    q.expires_ms = f_now(&r.hw) + 5000;
    CHECK(amusant_broker_submit(&r.broker, &q) == AMUSANT_PENDING);
    amusant_broker_step(&r.broker, &wait);
    CHECK(sink.replies == 2 && sink.last.status == AMUSANT_BUSY && r.hw.tx_started == 1);
    /* an unknown record */
    r.hw.clk += 3000000;
    q.id = 3;
    q.expires_ms = f_now(&r.hw) + 5000;
    strcpy(q.arg.send.record_id, "ir9");
    CHECK(amusant_broker_submit(&r.broker, &q) == AMUSANT_PENDING);
    amusant_broker_step(&r.broker, &wait);
    CHECK(sink.last.status == AMUSANT_NOT_FOUND && r.hw.tx_started == 1);
    /* the nosample flag reaches the service */
    q.id = 4;
    q.expires_ms = f_now(&r.hw) + 5000;
    strcpy(q.arg.send.record_id, "ir1");
    q.arg.send.no_sample = true;
    CHECK(amusant_broker_submit(&r.broker, &q) == AMUSANT_PENDING);
    amusant_broker_step(&r.broker, &wait);
    CHECK(sink.last.status == AMUSANT_SENT && r.hw.sampling_calls_off == 1 && r.hw.sampling_calls_on == 1);
    /* a plain send of a Muse request still works and is unchanged by the new action */
    q.kind = AMUSANT_ACT_IR_SEND;
    q.source = AMUSANT_SRC_MUSE;
    q.session_gen = r.broker.session_gen;
    q.id = 5;
    r.hw.clk += 3000000;
    q.expires_ms = f_now(&r.hw) + 5000;
    CHECK(amusant_broker_submit(&r.broker, &q) == AMUSANT_PENDING);
    amusant_broker_step(&r.broker, &wait);
    CHECK(sink.last.kind == AMUSANT_ACT_IR_SEND && sink.last.status == AMUSANT_SENT);
}

/* ------------------------------------------------------------------ the G9 / G10 states of the two gates together */

static void test_both_gates_on_pin_states_through_a_send_and_capture(void)
{
    rig_t r;
    rig_init(&r, true);
    CHECK(r.hw.g9 == PIN_OUTPUT_LOW && r.hw.g10 == PIN_G10_UNCONFIGURED && ops_on(&r.hw, G10) == 0); /* boot */
    amusant_sendcap_result_t res;
    run_sendcap(&r, &k_frame, true, AMUSANT_SENT, &res);
    /* during the send G10 was an RMT input (armed first) and G9 carried the RMT signal; after it both are back */
    int first_g10_open = -1, first_connect = -1;
    for (int i = 0; i < r.hw.n_ops; i++) {
        if (r.hw.ops[i].kind == OP_G10_OPEN && first_g10_open < 0) {
            first_g10_open = i;
        }
        if (r.hw.ops[i].kind == OP_CONNECT && first_connect < 0) {
            first_connect = i;
        }
    }
    CHECK(first_g10_open >= 0 && first_connect >= 0 && first_g10_open < first_connect);
    CHECK(r.hw.g9 == PIN_OUTPUT_LOW && r.hw.g10 == PIN_G10_UNCONFIGURED && r.hw.violations == 0);
    /* every pin call is on the pin of its gate: the emitter gate's on G9, the receiver gate's on G10 */
    for (int i = 0; i < r.hw.n_ops; i++) {
        CHECK((r.hw.ops[i].pin == G9) == (r.hw.ops[i].kind == OP_LOW || r.hw.ops[i].kind == OP_CONNECT));
    }
    /* the emitter gate has no function that could name G10: its port has pin_low and pin_connect for one pin each */
    CHECK(sizeof(amusant_ir_ext_tx_port_t) == 8 * sizeof(void *));
}

int main(void)
{
    test_sampler_math_and_thresholds();
    test_boot_and_claim_drive_g9_low_and_nothing_else();
    test_boot_failure_fails_every_send_closed();
    test_every_send_path_drives_both_outputs();
    test_bad_signal_index_refuses_before_transmitting();
    test_every_exit_path_ends_with_g9_low();
    test_sampling_schedule_and_gaps_in_every_path();
    test_no_sample_without_a_claim_or_after_the_release();
    test_tolerance_rule();
    test_comparator_nec();
    test_comparator_ac344();
    test_sendcap_nec_and_ac344();
    test_sendcap_failures_and_refusals();
    test_broker_admits_sendcap_for_the_bench_only();
    test_both_gates_on_pin_states_through_a_send_and_capture();
    printf("amusant_ir_ext_tx_test: %d checks, %d failure(s)\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}

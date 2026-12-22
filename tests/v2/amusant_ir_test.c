/*
 * Host tests for the G1 task 4 IR pieces: NEC codec (amusant_nec.c), lease
 * manager (amusant_lease.c), IR service state machine (amusant_ir.c) and
 * action broker (amusant_broker.c).
 * Build and run: python tests/v2/run_host_c_tests.py
 *
 * The code under test is the real code. Only its ports are fakes: a fake
 * board/RMT port that counts every call and can fail any acquisition, a fake
 * clock, a fake lock and a fake record store. Nothing here touches hardware
 * or appliances. Randomized cases use a fixed-seed xorshift generator
 * (200+ cases per property) so failures are reproducible.
 */
#include "amusant_broker.h"
#include "amusant_ir.h"
#include "amusant_lease.h"
#include "amusant_records.h"
#include "amusant_nec.h"
#include "amusant_tools.h"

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

static uint32_t g_rng = 0x2545F491u;
static uint32_t rnd32(void)
{
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 17;
    g_rng ^= g_rng << 5;
    return g_rng;
}
static uint32_t rnd_range(uint32_t lo, uint32_t hi) /* inclusive */
{
    return lo + rnd32() % (hi - lo + 1u);
}

/* ======================================================================= NEC codec */

/* Public M5Stack StickS3 IR example capture (docs.m5stack.com, "IR PULSE"
 * dump): mark/space pairs in microseconds, receiver active low. Not a
 * household code; it decodes to standard NEC address 0xE8, command 0x3D. */
static const uint16_t k_vendor[34][2] = {
    {9008, 4488}, {591, 568}, {538, 567}, {565, 567}, {536, 1700}, {563, 567}, {540, 1724}, {540, 1696},
    {538, 1726}, {538, 1698}, {540, 1722}, {542, 1696}, {539, 591}, {540, 1697}, {538, 594}, {538, 566},
    {566, 566},  {540, 1697}, {567, 564}, {538, 1699}, {565, 1698}, {541, 1696}, {567, 1695}, {540, 592},
    {540, 564},  {538, 594},  {542, 1696}, {564, 566}, {540, 566}, {566, 565}, {538, 566}, {570, 1667},
    {567, 1697}, {567, 0},
};

static size_t vendor_rx_words(uint32_t *w)
{
    for (size_t i = 0; i < 34; i++) {
        w[i] = amusant_rmt_word(k_vendor[i][0], false, k_vendor[i][1], true); /* mark low, space high */
    }
    return 34;
}

static void test_vendor_capture(void)
{
    uint32_t w[34];
    size_t n = vendor_rx_words(w);
    amusant_ir_pulse_t p[AMUSANT_IR_RX_MAX_WORDS];
    amusant_nec_result_t err;
    size_t pairs = amusant_ir_rx_to_pulses(w, n, false, p, AMUSANT_IR_RX_MAX_WORDS, &err);
    CHECK(err == AMUSANT_NEC_OK && pairs == 34);
    amusant_nec_frame_t f;
    CHECK(amusant_nec_decode(p, pairs, &f) == AMUSANT_NEC_OK);
    CHECK(f.variant == AMUSANT_NEC_STANDARD && f.address == 0xE8 && f.command == 0x3D);
    CHECK(amusant_nec_frame_valid(&f));
    /* Wrong polarity (as if the receiver were active high) is rejected, never decoded. */
    CHECK(amusant_ir_rx_to_pulses(w, n, true, p, AMUSANT_IR_RX_MAX_WORDS, &err) == 0 && err == AMUSANT_NEC_BAD_LEVEL);
}

static amusant_nec_frame_t random_frame(void)
{
    amusant_nec_frame_t f;
    memset(&f, 0, sizeof(f));
    f.command = (uint8_t)rnd32();
    if (rnd32() & 1) {
        f.variant = AMUSANT_NEC_STANDARD;
        f.address = (uint16_t)(rnd32() & 0xFF);
    } else {
        f.variant = AMUSANT_NEC_EXTENDED;
        do {
            f.address = (uint16_t)rnd32();
        } while ((uint8_t)(f.address >> 8) == (uint8_t)~(uint8_t)f.address);
    }
    return f;
}

static uint16_t jitter(uint32_t nominal, uint32_t lo, uint32_t hi)
{
    /* Anywhere inside the accepted window, biased around the nominal value. */
    uint32_t a = nominal - (nominal - lo) * 9u / 10u;
    uint32_t b = nominal + (hi - nominal) * 9u / 10u;
    return (uint16_t)rnd_range(a, b);
}

/* Property: valid frames round-trip through encode -> receiver jitter -> decode. */
static void test_round_trip_property(void)
{
    for (int i = 0; i < 300; i++) {
        amusant_nec_frame_t f = random_frame();
        CHECK(amusant_nec_frame_valid(&f));
        amusant_ir_pulse_t p[34];
        CHECK(amusant_nec_encode_pulses(&f, p, 34) == 34);
        p[0].mark_us = jitter(9000, AMUSANT_NEC_LEADER_MARK_MIN, AMUSANT_NEC_LEADER_MARK_MAX);
        p[0].space_us = jitter(4500, AMUSANT_NEC_LEADER_SPACE_MIN, AMUSANT_NEC_LEADER_SPACE_MAX);
        for (int b = 1; b <= 33; b++) {
            p[b].mark_us = jitter(560, AMUSANT_NEC_BIT_MARK_MIN, AMUSANT_NEC_BIT_MARK_MAX);
            if (b < 33) {
                p[b].space_us = p[b].space_us == 1690
                                    ? jitter(1690, AMUSANT_NEC_ONE_SPACE_MIN, AMUSANT_NEC_ONE_SPACE_MAX)
                                    : jitter(560, AMUSANT_NEC_ZERO_SPACE_MIN, AMUSANT_NEC_ZERO_SPACE_MAX);
            }
        }
        amusant_nec_frame_t g;
        CHECK(amusant_nec_decode(p, 34, &g) == AMUSANT_NEC_OK);
        CHECK(g.variant == f.variant && g.address == f.address && g.command == f.command);
    }
}

/* Property: TX words are bounded, carry no premature end marker, keep the NEC
 * period between frame starts, and the first 34 words decode to the frame. */
static void test_tx_words_property(void)
{
    for (int i = 0; i < 300; i++) {
        amusant_nec_frame_t f = random_frame();
        unsigned repeats = rnd32() % (AMUSANT_NEC_MAX_REPEATS + 1);
        uint32_t w[64];
        int n = amusant_nec_build_tx(&f, repeats, w, 64);
        CHECK(n > 0 && n <= (int)AMUSANT_IR_TX_MAX_WORDS);
        CHECK(n == 34 + 3 * (int)repeats);
        uint64_t total = 0;
        for (int k = 0; k < n; k++) {
            uint32_t d0 = w[k] & 0x7FFF, d1 = (w[k] >> 16) & 0x7FFF;
            CHECK(d0 > 0);
            CHECK(d1 > 0 || k == n - 1); /* only the last word ends the transmission */
            CHECK(((w[k] >> 31) & 1u) == 0); /* spaces are carrier-off */
            total += d0 + d1;
        }
        CHECK((w[n - 1] >> 16) == 0);
        /* frame start to the last repeat start is exactly repeats x 108 ms */
        if (repeats) {
            uint64_t last_rep = AMUSANT_NEC_LEADER_MARK_US + AMUSANT_NEC_REPEAT_SPACE_US + AMUSANT_NEC_BIT_MARK_US;
            CHECK(total - last_rep == (uint64_t)repeats * AMUSANT_NEC_PERIOD_US);
        }
        amusant_ir_pulse_t p[34];
        amusant_nec_result_t err;
        uint32_t frame_words[34];
        memcpy(frame_words, w, sizeof(frame_words));
        frame_words[33] &= 0xFFFFu; /* cut at the stop mark as a receiver would */
        CHECK(amusant_ir_rx_to_pulses(frame_words, 34, true, p, 34, &err) == 34 && err == AMUSANT_NEC_OK);
        amusant_nec_frame_t g;
        CHECK(amusant_nec_decode(p, 34, &g) == AMUSANT_NEC_OK && g.address == f.address && g.command == f.command &&
              g.variant == f.variant);
    }
    amusant_nec_frame_t f = {0x10, 0x20, AMUSANT_NEC_STANDARD};
    uint32_t w[64];
    CHECK(amusant_nec_build_tx(&f, AMUSANT_NEC_MAX_REPEATS + 1, w, 64) == -1); /* unbounded repeats refused */
    CHECK(amusant_nec_build_tx(&f, 0, w, 33) == -1);                         /* cap too small */
    CHECK(amusant_nec_build_tx(NULL, 0, w, 64) == -1);
}

static void nominal_frame(amusant_ir_pulse_t *p)
{
    amusant_nec_frame_t f = {0x04, 0x08, AMUSANT_NEC_STANDARD};
    amusant_nec_encode_pulses(&f, p, 34);
}

static void test_malformed(void)
{
    amusant_ir_pulse_t p[AMUSANT_IR_RX_MAX_WORDS];
    amusant_nec_frame_t f;
    /* repeat code alone: valid NEC, never a new command */
    amusant_ir_pulse_t rep[2] = {{9000, 2250}, {560, 0}};
    CHECK(amusant_nec_decode(rep, 2, &f) == AMUSANT_NEC_REPEAT_ONLY);
    rep[0].space_us = 3000; /* between the repeat and the frame leader windows */
    CHECK(amusant_nec_decode(rep, 2, &f) == AMUSANT_NEC_BAD_LEADER);
    CHECK(amusant_nec_decode(p, 0, &f) == AMUSANT_NEC_EMPTY);
    CHECK(amusant_nec_decode(NULL, 34, &f) == AMUSANT_NEC_BAD_ARG);
    nominal_frame(p);
    for (size_t n = 1; n <= AMUSANT_IR_RX_MAX_WORDS; n++) {
        if (n != 2 && n != 34) {
            CHECK(amusant_nec_decode(p, n, &f) == AMUSANT_NEC_BAD_LENGTH); /* truncated, merged or other protocol */
        }
    }
    nominal_frame(p);
    p[0].mark_us = 6000;
    CHECK(amusant_nec_decode(p, 34, &f) == AMUSANT_NEC_BAD_LEADER);
    nominal_frame(p);
    p[0].space_us = 2250; /* a repeat leader on a 34-pair capture */
    CHECK(amusant_nec_decode(p, 34, &f) == AMUSANT_NEC_BAD_LEADER);
    nominal_frame(p);
    p[7].mark_us = 1200;
    CHECK(amusant_nec_decode(p, 34, &f) == AMUSANT_NEC_BAD_BIT);
    nominal_frame(p);
    p[9].space_us = 1100; /* between the 0 and 1 windows */
    CHECK(amusant_nec_decode(p, 34, &f) == AMUSANT_NEC_BAD_BIT);
    nominal_frame(p);
    p[33].mark_us = 100;
    CHECK(amusant_nec_decode(p, 34, &f) == AMUSANT_NEC_BAD_STOP);
    nominal_frame(p);
    /* flip one command bit: command no longer matches its inverse (not NEC) */
    p[17].space_us = p[17].space_us == 1690 ? 560 : 1690;
    CHECK(amusant_nec_decode(p, 34, &f) == AMUSANT_NEC_BAD_CHECK);
    /* invalid frames are refused by the encoder and the TX builder */
    amusant_nec_frame_t bad_std = {0x100, 1, AMUSANT_NEC_STANDARD};
    amusant_nec_frame_t bad_ext = {(uint16_t)(0x12 | (uint16_t)((uint8_t)~0x12) << 8), 1, AMUSANT_NEC_EXTENDED};
    amusant_nec_frame_t bad_var = {1, 1, 7};
    uint32_t w[64];
    CHECK(!amusant_nec_frame_valid(&bad_std) && !amusant_nec_frame_valid(&bad_ext) && !amusant_nec_frame_valid(&bad_var));
    CHECK(amusant_nec_encode_pulses(&bad_ext, p, 34) == 0 && amusant_nec_build_tx(&bad_ext, 0, w, 64) == -1);
    /* rx conversion bounds */
    amusant_nec_result_t err;
    uint32_t rx[70];
    for (int i = 0; i < 70; i++) {
        rx[i] = amusant_rmt_word(560, false, 560, true);
    }
    CHECK(amusant_ir_rx_to_pulses(rx, 70, false, p, AMUSANT_IR_RX_MAX_WORDS, &err) == 0 && err == AMUSANT_NEC_BAD_LENGTH);
    rx[3] = amusant_rmt_word(560, false, 0, false); /* end of signal, then more symbols */
    CHECK(amusant_ir_rx_to_pulses(rx, 10, false, p, AMUSANT_IR_RX_MAX_WORDS, &err) == 0 && err == AMUSANT_NEC_BAD_LENGTH);
    rx[0] = amusant_rmt_word(0, false, 560, true);
    CHECK(amusant_ir_rx_to_pulses(rx, 3, false, p, AMUSANT_IR_RX_MAX_WORDS, &err) == 0 && err == AMUSANT_NEC_BAD_LEVEL);
    CHECK(amusant_ir_rx_to_pulses(rx, 0, false, p, AMUSANT_IR_RX_MAX_WORDS, &err) == 0 && err == AMUSANT_NEC_EMPTY);
    CHECK(strcmp(amusant_nec_result_name(AMUSANT_NEC_REPEAT_ONLY), "repeat_only") == 0);
    CHECK(strcmp(amusant_nec_result_name((amusant_nec_result_t)99), "bad_arg") == 0);
}

/* Property: random noise never decodes to something that is not a canonical
 * frame, and whatever decodes re-encodes to the same frame. */
static void test_noise_property(void)
{
    int decoded = 0;
    for (int i = 0; i < 2000; i++) {
        amusant_ir_pulse_t p[AMUSANT_IR_RX_MAX_WORDS];
        size_t n = (i % 3 == 0) ? 34 : rnd_range(0, AMUSANT_IR_RX_MAX_WORDS);
        for (size_t k = 0; k < n; k++) {
            p[k].mark_us = (uint16_t)rnd_range(1, 12000);
            p[k].space_us = (uint16_t)rnd_range(0, 12000);
        }
        if (i % 3 == 0) { /* near-NEC: a real frame, jittered across (and past) the window edges */
            amusant_nec_frame_t src = random_frame();
            amusant_nec_encode_pulses(&src, p, 34);
            for (size_t k = 0; k < 34; k++) {
                p[k].mark_us = (uint16_t)(p[k].mark_us + rnd_range(0, 500) - 250);
                if (k < 33) {
                    p[k].space_us = (uint16_t)(p[k].space_us + rnd_range(0, 700) - 350);
                }
            }
        }
        amusant_nec_frame_t f;
        amusant_nec_result_t r = amusant_nec_decode(p, n, &f);
        CHECK(r >= AMUSANT_NEC_OK && r < AMUSANT_NEC_RESULT_COUNT_);
        if (r == AMUSANT_NEC_OK) {
            decoded++;
            CHECK(amusant_nec_frame_valid(&f));
            amusant_ir_pulse_t q[34];
            amusant_nec_frame_t g;
            CHECK(amusant_nec_encode_pulses(&f, q, 34) == 34 && amusant_nec_decode(q, 34, &g) == AMUSANT_NEC_OK);
            CHECK(g.address == f.address && g.command == f.command && g.variant == f.variant);
        }
    }
    CHECK(decoded > 0); /* the near-NEC cases exercise the accept path too */
}

static void test_fingerprint(void)
{
    amusant_nec_frame_t a = {0xE8, 0x3D, AMUSANT_NEC_STANDARD}, b = a;
    CHECK(amusant_nec_fingerprint(&a) == amusant_nec_fingerprint(&b));
    b.command = 0x3E;
    CHECK(amusant_nec_fingerprint(&a) != amusant_nec_fingerprint(&b));
    CHECK(amusant_nec_fingerprint(NULL) == 0);
}

/* ======================================================================= fakes */

typedef struct {
    int locks, unlocks, fail_next;
    int skip; /* the next `skip` lock calls succeed before fail_next applies (fail the Nth call) */
} fake_lock_t;

static bool fl_lock(void *ctx)
{
    fake_lock_t *l = ctx;
    if (l->skip > 0) {
        l->skip--;
    } else if (l->fail_next > 0) {
        l->fail_next--;
        return false;
    }
    l->locks++;
    return true;
}
static void fl_unlock(void *ctx)
{
    ((fake_lock_t *)ctx)->unlocks++;
}

enum { F_NONE = 0, F_AUDIO, F_RAIL, F_RX_OPEN, F_RX_ARM, F_TX_OPEN, F_TX_SEND, F_RX_TAKE };

typedef struct {
    uint32_t now;
    int fail_at;               /* F_* */
    amusant_status_t fail_status;
    /* counters */
    int physical;              /* every port call except now_ms */
    int rail_release_fail;     /* the next N rail releases fail and leave the rail on (board keeps the claim) */
    int rail_release_calls;    /* every rail_release call, failed or not */
    int audio_begin, audio_end, rail_claim, rail_release, rx_open, rx_close, rx_arm, tx_open, tx_close, tx_sends;
    bool amp_excluded, rail_on, rx_is_open, tx_is_open;
    uint32_t epoch;
    bool preempt;
    /* scripted captures, delivered on rx_take once armed */
    const uint32_t *cap_words[20];
    size_t cap_n[20];
    int cap_count, cap_next;
    bool armed;
    int order[16];
    int order_n;
} fake_hw_t;

static void note(fake_hw_t *h, int what)
{
    h->physical++;
    if (h->order_n < 16) {
        h->order[h->order_n++] = what;
    }
}

static amusant_status_t fh_rail_claim(void *ctx)
{
    fake_hw_t *h = ctx;
    note(h, F_RAIL);
    if (h->fail_at == F_RAIL) {
        return h->fail_status;
    }
    CHECK(!h->rail_on);
    h->rail_claim++;
    h->rail_on = true;
    return AMUSANT_OK;
}
static amusant_status_t fh_rail_release(void *ctx)
{
    fake_hw_t *h = ctx;
    h->physical++;
    h->rail_release_calls++;
    CHECK(h->rail_on); /* never released without a claim, never again after a successful release */
    if (h->rail_release_fail > 0) {
        h->rail_release_fail--;
        return AMUSANT_IO_ERROR; /* the claim is kept and the rail stays on */
    }
    h->rail_release++;
    h->rail_on = false;
    return AMUSANT_OK;
}
static amusant_status_t fh_audio_begin(void *ctx, uint32_t *epoch)
{
    fake_hw_t *h = ctx;
    note(h, F_AUDIO);
    if (h->fail_at == F_AUDIO) {
        return h->fail_status;
    }
    CHECK(!h->amp_excluded);
    h->audio_begin++;
    h->amp_excluded = true;
    *epoch = h->epoch;
    return AMUSANT_OK;
}
static void fh_audio_end(void *ctx)
{
    fake_hw_t *h = ctx;
    h->physical++;
    CHECK(h->amp_excluded);
    h->audio_end++;
    h->amp_excluded = false;
}
static bool fh_preempted(void *ctx, uint32_t epoch)
{
    fake_hw_t *h = ctx;
    return h->preempt || epoch != h->epoch;
}
static amusant_status_t fh_rx_open(void *ctx)
{
    fake_hw_t *h = ctx;
    note(h, F_RX_OPEN);
    if (h->fail_at == F_RX_OPEN) {
        return h->fail_status;
    }
    CHECK(!h->rx_is_open && h->rail_on && h->amp_excluded); /* RX only with the rail on and the amp off */
    h->rx_open++;
    h->rx_is_open = true;
    return AMUSANT_OK;
}
static amusant_status_t fh_rx_arm(void *ctx)
{
    fake_hw_t *h = ctx;
    note(h, F_RX_ARM);
    if (h->fail_at == F_RX_ARM) {
        return h->fail_status;
    }
    CHECK(h->rx_is_open);
    h->rx_arm++;
    h->armed = true;
    return AMUSANT_OK;
}
static amusant_status_t fh_rx_take(void *ctx, const uint32_t **words, size_t *n)
{
    fake_hw_t *h = ctx;
    h->physical++;
    if (h->fail_at == F_RX_TAKE) {
        return AMUSANT_IO_ERROR;
    }
    if (!h->armed || h->cap_next >= h->cap_count) {
        return AMUSANT_PENDING;
    }
    h->armed = false; /* one capture per arm */
    *words = h->cap_words[h->cap_next];
    *n = h->cap_n[h->cap_next];
    h->cap_next++;
    return AMUSANT_OK;
}
static void fh_rx_close(void *ctx)
{
    fake_hw_t *h = ctx;
    h->physical++;
    CHECK(h->rx_is_open);
    h->rx_close++;
    h->rx_is_open = false;
}
static amusant_status_t fh_tx_open(void *ctx)
{
    fake_hw_t *h = ctx;
    note(h, F_TX_OPEN);
    if (h->fail_at == F_TX_OPEN) {
        return h->fail_status;
    }
    CHECK(!h->tx_is_open && h->rail_on);
    h->tx_open++;
    h->tx_is_open = true;
    return AMUSANT_OK;
}
static amusant_status_t fh_tx_send(void *ctx, const uint32_t *words, size_t n, uint32_t timeout_ms)
{
    fake_hw_t *h = ctx;
    note(h, F_TX_SEND);
    CHECK(h->tx_is_open && words && n > 0 && n <= AMUSANT_IR_TX_MAX_WORDS && timeout_ms > 0);
    h->tx_sends++; /* the physical transmission counter */
    return h->fail_at == F_TX_SEND ? h->fail_status : AMUSANT_OK;
}
static void fh_tx_close(void *ctx)
{
    fake_hw_t *h = ctx;
    h->physical++;
    CHECK(h->tx_is_open);
    h->tx_close++;
    h->tx_is_open = false;
}
static uint32_t fh_now(void *ctx)
{
    return ((fake_hw_t *)ctx)->now;
}

typedef struct {
    fake_hw_t hw;
    fake_lock_t lease_lock, broker_lock;
    amusant_lease_mgr_t leases;
    amusant_ir_t ir;
} rig_t;

static void rig_init(rig_t *r, bool enabled, bool rail_allowed)
{
    memset(r, 0, sizeof(*r));
    r->hw.now = 0xFFFFF000u; /* close to the 32-bit wrap: deadlines must be wrap-safe */
    const amusant_ir_port_t port = {
        fh_rail_claim, fh_rail_release, fh_audio_begin, fh_audio_end, fh_preempted, fh_rx_open, fh_rx_arm,
        fh_rx_take,    fh_rx_close,     fh_tx_open,     fh_tx_send,   fh_tx_close,  fh_now,    &r->hw,    NULL,
        NULL, /* rx_summary */
        NULL, /* tx_send_long: this rig has no built-in long frames */
        NULL, /* tx_long_known */
    };
    amusant_lease_init(&r->leases, (amusant_lock_port_t){fl_lock, fl_unlock, &r->lease_lock});
    amusant_ir_init(&r->ir, &port, &r->leases, (amusant_ir_policy_t){enabled, rail_allowed, false});
}

/* Everything acquired was released exactly once; nothing is left on. */
static void check_released(const rig_t *r)
{
    const fake_hw_t *h = &r->hw;
    CHECK(h->audio_begin == h->audio_end);
    CHECK(h->rail_claim == h->rail_release);
    CHECK(h->rx_open == h->rx_close);
    CHECK(h->tx_open == h->tx_close);
    CHECK(!h->amp_excluded && !h->rail_on && !h->rx_is_open && !h->tx_is_open);
    CHECK(r->leases.held == 0);
    CHECK(amusant_ir_state(&r->ir) == AMUSANT_IR_OFF);
    CHECK(r->ir.have == 0);
    CHECK(r->lease_lock.locks == r->lease_lock.unlocks);
}

static uint32_t g_vendor_words[34];
static uint32_t g_repeat_words[2];
static uint32_t g_noise_words[5];

static void init_fixtures(void)
{
    vendor_rx_words(g_vendor_words);
    g_repeat_words[0] = amusant_rmt_word(9000, false, 2250, true);
    g_repeat_words[1] = amusant_rmt_word(560, false, 0, true);
    for (int i = 0; i < 5; i++) {
        g_noise_words[i] = amusant_rmt_word(300 + 100 * (uint32_t)i, false, i == 4 ? 0 : 800, true);
    }
}

static void script(fake_hw_t *h, const uint32_t *w, size_t n)
{
    h->cap_words[h->cap_count] = w;
    h->cap_n[h->cap_count] = n;
    h->cap_count++;
}

/* ======================================================================= lease manager */

static void test_leases(void)
{
    fake_lock_t lk = {0};
    amusant_lease_mgr_t m;
    amusant_lease_init(&m, (amusant_lock_port_t){fl_lock, fl_unlock, &lk});
    CHECK(amusant_lease_try(&m, AMUSANT_LEASE_IR_RX | AMUSANT_LEASE_RAIL_5V, AMUSANT_OWNER_IR));
    CHECK(!amusant_lease_try(&m, AMUSANT_LEASE_IR_TX, AMUSANT_OWNER_IR));      /* one IR transaction */
    CHECK(!amusant_lease_try(&m, AMUSANT_LEASE_RAIL_5V, AMUSANT_OWNER_IR));    /* exclusive */
    CHECK(amusant_lease_try(&m, AMUSANT_LEASE_MOTION, AMUSANT_OWNER_IR));      /* independent */
    CHECK(!amusant_lease_try(&m, 1u << 7, AMUSANT_OWNER_IR));                  /* unknown bit */
    CHECK(!amusant_lease_try(&m, 0, AMUSANT_OWNER_IR));
    CHECK(!amusant_lease_try(&m, AMUSANT_LEASE_UI_TOOL, AMUSANT_OWNER_NONE));
    CHECK(amusant_lease_release(&m, AMUSANT_LEASE_IR_RX | AMUSANT_LEASE_RAIL_5V, (amusant_owner_t)2) == 0); /* not the owner */
    CHECK(amusant_lease_release(&m, AMUSANT_LEASE_IR_RX | AMUSANT_LEASE_IR_TX, AMUSANT_OWNER_IR) == AMUSANT_LEASE_IR_RX);
    CHECK(amusant_lease_held(&m) == (AMUSANT_LEASE_RAIL_5V | AMUSANT_LEASE_MOTION));
    lk.fail_next = 1;
    CHECK(!amusant_lease_try(&m, AMUSANT_LEASE_IR_TX, AMUSANT_OWNER_IR)); /* lock timeout: fail closed */
    CHECK(amusant_lease_release(&m, AMUSANT_LEASE_KNOWN_MASK_, AMUSANT_OWNER_IR) ==
          (AMUSANT_LEASE_RAIL_5V | AMUSANT_LEASE_MOTION));
    CHECK(amusant_lease_held(&m) == 0 && lk.locks == lk.unlocks && m.denied == 3); /* conflict, exclusive, lock */
}

/* ======================================================================= RX as the driver delivers it */

/* Symbols exactly as the RMT driver hands them over from an active-low receiver (vendor dump: marks are
 * level 0, spaces level 1, the last symbol ends with duration1 = 0, whose level is not significant). */
static size_t hw_words(const amusant_ir_pulse_t *p, size_t pairs, bool end_level, uint32_t *w)
{
    for (size_t i = 0; i < pairs; i++) {
        bool last = i + 1 == pairs;
        w[i] = amusant_rmt_word(p[i].mark_us, false, last ? 0 : p[i].space_us, last ? end_level : true);
    }
    return pairs;
}

static uint16_t scale_pct(uint32_t nominal, uint32_t pct_lo, uint32_t pct_hi)
{
    return (uint16_t)(nominal * rnd_range(pct_lo, pct_hi) / 100u);
}

/* Real remotes and receivers stretch or shrink marks and spaces (receiver AGC, RC tolerances): every
 * interval of a frame shifted by up to +-25 % must still learn, the end-marker level must not matter. */
static void test_rx_hardware_shapes(void)
{
    uint32_t w[34];
    amusant_ir_pulse_t p[34];
    for (int i = 0; i < 400; i++) {
        amusant_nec_frame_t f = random_frame();
        CHECK(amusant_nec_encode_pulses(&f, p, 34) == 34);
        for (int b = 0; b < 34; b++) {
            p[b].mark_us = scale_pct(p[b].mark_us, 75, 125);
            if (b < 33) {
                p[b].space_us = scale_pct(p[b].space_us, 75, 125);
            }
        }
        size_t n = hw_words(p, 34, (i & 1) != 0, w);
        amusant_ir_pulse_t q[AMUSANT_IR_RX_MAX_WORDS];
        amusant_nec_result_t err;
        size_t pairs = amusant_ir_rx_to_pulses(w, n, false, q, AMUSANT_IR_RX_MAX_WORDS, &err);
        amusant_nec_frame_t g;
        CHECK(err == AMUSANT_NEC_OK && pairs == 34);
        CHECK(amusant_nec_decode(q, pairs, &g) == AMUSANT_NEC_OK);
        CHECK(g.variant == f.variant && g.address == f.address && g.command == f.command);
    }
    /* repeat frame, 25 % either way, and the longest leader space seen on cheap remotes */
    uint32_t rw[2] = {amusant_rmt_word(9000 * 75 / 100, false, 2250 * 125 / 100, true), amusant_rmt_word(560 * 125 / 100, false, 0, false)};
    amusant_ir_pulse_t q[4];
    amusant_nec_result_t err;
    size_t pairs = amusant_ir_rx_to_pulses(rw, 2, false, q, 4, &err);
    amusant_nec_frame_t g;
    CHECK(pairs == 2 && amusant_nec_decode(q, pairs, &g) == AMUSANT_NEC_REPEAT_ONLY);
    /* A line that idles low (receiver output not reaching the input-high threshold) produces marks at
     * level 1: that is bad_level, not a silent decode. */
    uint32_t inv[34];
    for (size_t i = 0; i < 34; i++) {
        inv[i] = amusant_rmt_word(k_vendor[i][0], true, k_vendor[i][1], false);
    }
    CHECK(amusant_ir_rx_to_pulses(inv, 34, false, q, 4, &err) == 0 && err == AMUSANT_NEC_BAD_LEVEL);
}

typedef struct {
    int calls;
    amusant_nec_result_t reason[8];
    size_t n[8];
    uint32_t first_word[8];
} diag_rec_t;

static diag_rec_t g_diag;

static void rec_diag(void *ctx, const uint32_t *words, size_t n, amusant_nec_result_t reason)
{
    (void)ctx; /* the fake hardware owns the port context */
    diag_rec_t *d = &g_diag;
    if (d->calls < 8) {
        d->reason[d->calls] = reason;
        d->n[d->calls] = n;
        d->first_word[d->calls] = words[0];
    }
    d->calls++;
}

/* The rejected-capture hook sees every rejected capture (with the reason) and none that learned. */
static void test_rx_diag_hook(void)
{
    rig_t r;
    memset(&g_diag, 0, sizeof(g_diag));
    rig_init(&r, true, true);
    r.ir.port.rx_diag = rec_diag;
    amusant_ir_learn_result_t res;
    CHECK(amusant_ir_learn_begin(&r.ir, 10000) == AMUSANT_PENDING);
    script(&r.hw, g_noise_words, 5);
    script(&r.hw, g_repeat_words, 2);
    script(&r.hw, g_vendor_words, 34);
    amusant_status_t st = AMUSANT_PENDING;
    for (int i = 0; i < 10 && st == AMUSANT_PENDING; i++) {
        st = amusant_ir_learn_poll(&r.ir, &res);
    }
    CHECK(st == AMUSANT_OK && r.ir.stats.rejected_captures == 2 && r.ir.stats.last_reject == AMUSANT_NEC_REPEAT_ONLY);
    CHECK(res.rejected == 2);
    check_released(&r);
}
/* ======================================================================= IR service */

static void test_learn_happy_path(void)
{
    rig_t r;
    rig_init(&r, true, true);
    CHECK(amusant_ir_learn_begin(&r.ir, 10000) == AMUSANT_PENDING);
    CHECK(amusant_ir_state(&r.ir) == AMUSANT_IR_RX_LEARN);
    CHECK(r.leases.held == (AMUSANT_LEASE_IR_RX | AMUSANT_LEASE_RAIL_5V | AMUSANT_LEASE_AUDIO_EXCL));
    /* acquisition order: amp off, rail on, channel, arm */
    CHECK(r.hw.order_n == 4 && r.hw.order[0] == F_AUDIO && r.hw.order[1] == F_RAIL && r.hw.order[2] == F_RX_OPEN &&
          r.hw.order[3] == F_RX_ARM);
    amusant_ir_learn_result_t res;
    CHECK(amusant_ir_learn_poll(&r.ir, &res) == AMUSANT_PENDING);
    r.hw.now += 3000;
    script(&r.hw, g_repeat_words, 2); /* a held button's repeat first: skipped */
    script(&r.hw, g_vendor_words, 34);
    CHECK(amusant_ir_learn_poll(&r.ir, &res) == AMUSANT_PENDING);
    CHECK(amusant_ir_learn_poll(&r.ir, &res) == AMUSANT_OK);
    CHECK(res.status == AMUSANT_OK && res.frame.address == 0xE8 && res.frame.command == 0x3D && res.rejected == 1 &&
          res.last_reject == AMUSANT_NEC_REPEAT_ONLY);
    CHECK(r.hw.rx_arm == 2 && r.hw.tx_sends == 0);
    check_released(&r);
    CHECK(amusant_ir_learn_poll(&r.ir, &res) == AMUSANT_INVALID); /* no session any more */
}

static void test_learn_terminal_paths(void)
{
    amusant_ir_learn_result_t res;
    rig_t r;
    /* timeout (deadline across the 32-bit wrap) */
    rig_init(&r, true, true);
    CHECK(amusant_ir_learn_begin(&r.ir, 10000) == AMUSANT_PENDING);
    r.hw.now += 9999;
    CHECK(amusant_ir_learn_poll(&r.ir, &res) == AMUSANT_PENDING);
    r.hw.now += 1;
    CHECK(amusant_ir_learn_poll(&r.ir, &res) == AMUSANT_TIMEOUT);
    check_released(&r);
    /* cancel */
    rig_init(&r, true, true);
    CHECK(amusant_ir_learn_begin(&r.ir, 5000) == AMUSANT_PENDING);
    amusant_ir_cancel(&r.ir);
    CHECK(amusant_ir_learn_poll(&r.ir, &res) == AMUSANT_CANCELLED);
    check_released(&r);
    amusant_ir_cancel(&r.ir); /* idle: no effect */
    CHECK(!r.ir.cancel);
    /* audio preempts: speaker audio ended the exclusion */
    rig_init(&r, true, true);
    CHECK(amusant_ir_learn_begin(&r.ir, 5000) == AMUSANT_PENDING);
    r.hw.epoch++;
    CHECK(amusant_ir_learn_poll(&r.ir, &res) == AMUSANT_PREEMPTED);
    check_released(&r);
    /* bounded rejected captures */
    rig_init(&r, true, true);
    CHECK(amusant_ir_learn_begin(&r.ir, 10000) == AMUSANT_PENDING);
    for (int i = 0; i < 20; i++) {
        script(&r.hw, g_noise_words, 5);
    }
    amusant_status_t st = AMUSANT_PENDING;
    int polls = 0;
    while (st == AMUSANT_PENDING && polls++ < 100) {
        st = amusant_ir_learn_poll(&r.ir, &res);
    }
    CHECK(st == AMUSANT_INVALID && res.rejected == AMUSANT_IR_LEARN_MAX_CAPTURES &&
          res.last_reject == AMUSANT_NEC_BAD_LENGTH);
    check_released(&r);
    /* driver error while waiting */
    rig_init(&r, true, true);
    CHECK(amusant_ir_learn_begin(&r.ir, 5000) == AMUSANT_PENDING);
    r.hw.fail_at = F_RX_TAKE;
    CHECK(amusant_ir_learn_poll(&r.ir, &res) == AMUSANT_IO_ERROR);
    check_released(&r);
    CHECK(r.ir.stats.learn_failed == 1);
}

/* Failure injection at every acquisition point: the error is returned, only
 * what was acquired is released, exactly once, and nothing is transmitted. */
static void test_failure_injection(void)
{
    const int learn_points[] = {F_AUDIO, F_RAIL, F_RX_OPEN, F_RX_ARM};
    const amusant_status_t errs[] = {AMUSANT_BUSY, AMUSANT_DENIED, AMUSANT_UNAVAILABLE, AMUSANT_RESOURCE_LOW,
                                     AMUSANT_IO_ERROR};
    for (size_t i = 0; i < sizeof(learn_points) / sizeof(learn_points[0]); i++) {
        for (size_t e = 0; e < sizeof(errs) / sizeof(errs[0]); e++) {
            rig_t r;
            rig_init(&r, true, true);
            r.hw.fail_at = learn_points[i];
            r.hw.fail_status = errs[e];
            CHECK(amusant_ir_learn_begin(&r.ir, 10000) == errs[e]);
            check_released(&r);
            CHECK(r.hw.tx_sends == 0);
            CHECK(r.hw.rail_claim == (learn_points[i] > F_RAIL ? 1 : 0));
            CHECK(r.hw.audio_begin == (learn_points[i] > F_AUDIO ? 1 : 0));
            CHECK(r.hw.rx_open == (learn_points[i] > F_RX_OPEN ? 1 : 0));
            /* the service is usable again */
            r.hw.fail_at = F_NONE;
            CHECK(amusant_ir_learn_begin(&r.ir, 10000) == AMUSANT_PENDING);
            amusant_ir_cancel(&r.ir);
            amusant_ir_learn_poll(&r.ir, NULL);
            check_released(&r);
        }
    }
    const int send_points[] = {F_RAIL, F_TX_OPEN, F_TX_SEND};
    amusant_nec_frame_t f = {0xE8, 0x3D, AMUSANT_NEC_STANDARD};
    for (size_t i = 0; i < sizeof(send_points) / sizeof(send_points[0]); i++) {
        for (size_t e = 0; e < sizeof(errs) / sizeof(errs[0]); e++) {
            rig_t r;
            rig_init(&r, true, true);
            r.hw.fail_at = send_points[i];
            r.hw.fail_status = errs[e];
            amusant_status_t st = amusant_ir_send(&r.ir, &f, 0);
            if (send_points[i] == F_TX_SEND) {
                CHECK(st == AMUSANT_IO_ERROR); /* a driver error after start is reported, never retried */
                CHECK(r.hw.tx_sends == 1);
            } else {
                CHECK(st == errs[e]);
                CHECK(r.hw.tx_sends == 0);
            }
            CHECK(r.hw.audio_begin == 0); /* TX does not touch the amp */
            check_released(&r);
        }
    }
    rig_t r;
    rig_init(&r, true, true);
    r.hw.fail_at = F_TX_SEND;
    r.hw.fail_status = AMUSANT_TIMEOUT;
    CHECK(amusant_ir_send(&r.ir, &f, 0) == AMUSANT_TIMEOUT);
    check_released(&r);
}

/* Property 1: no physical call at all when a gate refuses. */
static void test_denied_paths_make_no_physical_call(void)
{
    amusant_nec_frame_t f = {0xE8, 0x3D, AMUSANT_NEC_STANDARD};
    amusant_nec_frame_t bad = {0x1FF, 0x3D, AMUSANT_NEC_STANDARD};
    rig_t r;
    rig_init(&r, false, true);
    CHECK(amusant_ir_learn_begin(&r.ir, 10000) == AMUSANT_UNSUPPORTED);
    CHECK(amusant_ir_send(&r.ir, &f, 0) == AMUSANT_UNSUPPORTED);
    CHECK(r.hw.physical == 0);
    rig_init(&r, true, false); /* EXT_5V not allowed: fail closed */
    CHECK(amusant_ir_learn_begin(&r.ir, 10000) == AMUSANT_DENIED);
    CHECK(amusant_ir_send(&r.ir, &f, 0) == AMUSANT_DENIED);
    CHECK(r.hw.physical == 0);
    rig_init(&r, true, true);
    CHECK(amusant_ir_learn_begin(&r.ir, 999) == AMUSANT_INVALID);
    CHECK(amusant_ir_learn_begin(&r.ir, 10001) == AMUSANT_INVALID);
    CHECK(amusant_ir_send(&r.ir, &bad, 0) == AMUSANT_INVALID);
    CHECK(amusant_ir_send(&r.ir, &f, AMUSANT_NEC_MAX_REPEATS + 1) == AMUSANT_INVALID);
    CHECK(amusant_ir_send(&r.ir, NULL, 0) == AMUSANT_INVALID);
    CHECK(r.hw.physical == 0);
    /* lease lock timeout */
    r.lease_lock.fail_next = 1;
    CHECK(amusant_ir_send(&r.ir, &f, 0) == AMUSANT_BUSY);
    CHECK(r.hw.physical == 0);
    check_released(&r);
}

/* Contention: one IR transaction at a time; a held lease blocks without a physical call. */
static void test_contention(void)
{
    amusant_nec_frame_t f = {0xE8, 0x3D, AMUSANT_NEC_STANDARD};
    rig_t r;
    rig_init(&r, true, true);
    CHECK(amusant_ir_learn_begin(&r.ir, 10000) == AMUSANT_PENDING);
    int before = r.hw.physical;
    CHECK(amusant_ir_send(&r.ir, &f, 0) == AMUSANT_BUSY);
    CHECK(amusant_ir_learn_begin(&r.ir, 10000) == AMUSANT_BUSY);
    CHECK(r.hw.physical == before && r.hw.tx_sends == 0);
    amusant_ir_cancel(&r.ir);
    amusant_ir_learn_poll(&r.ir, NULL);
    check_released(&r);
    /* another owner of a lease bit (here: the rail held outside the service) */
    CHECK(amusant_lease_try(&r.leases, AMUSANT_LEASE_RAIL_5V, (amusant_owner_t)2) == false); /* owner 2 unknown */
    r.leases.held = AMUSANT_LEASE_RAIL_5V;      /* simulate a future second owner */
    r.leases.owner[2] = 2;
    before = r.hw.physical;
    CHECK(amusant_ir_send(&r.ir, &f, 0) == AMUSANT_BUSY);
    CHECK(amusant_ir_learn_begin(&r.ir, 10000) == AMUSANT_BUSY);
    CHECK(r.hw.physical == before);
    CHECK(amusant_lease_release(&r.leases, AMUSANT_LEASE_KNOWN_MASK_, AMUSANT_OWNER_IR) == 0); /* not ours */
    r.leases.held = 0;
    r.leases.owner[2] = 0;
    /* audio is playing: the amp exclusion is refused, the rail never comes on */
    r.hw.fail_at = F_AUDIO;
    r.hw.fail_status = AMUSANT_BUSY;
    r.hw.order_n = 0;
    int claims = r.hw.rail_claim;
    CHECK(amusant_ir_learn_begin(&r.ir, 10000) == AMUSANT_BUSY);
    CHECK(r.hw.rail_claim == claims && r.hw.order_n == 1 && r.hw.order[0] == F_AUDIO);
    check_released(&r);
    /* send succeeds with repeats; SENT is the driver result only */
    r.hw.fail_at = F_NONE;
    CHECK(amusant_ir_send(&r.ir, &f, 2) == AMUSANT_SENT);
    CHECK(r.hw.tx_sends == 1 && r.ir.stats.sent == 1);
    check_released(&r);
}

/* ======================================================================= broker */

#define MAX_IDS 512
typedef struct {
    int replies[MAX_IDS];
    amusant_status_t last[MAX_IDS];
    int total;
} reply_log_t;

static void on_reply(void *ctx, const amusant_reply_t *rep)
{
    reply_log_t *log = ctx;
    CHECK(rep->request_id < MAX_IDS);
    CHECK(!rep->appliance_state_known);
    if (rep->request_id < MAX_IDS) {
        log->replies[rep->request_id]++;
        log->last[rep->request_id] = rep->status;
    }
    log->total++;
}

typedef struct {
    bool exists, approved_for_muse, damaged;
} fake_store_t;

static amusant_status_t fs_resolve(void *ctx, const char *id, amusant_source_t src, amusant_nec_frame_t *out)
{
    fake_store_t *s = ctx;
    if (!s->exists || strcmp(id, "tv.power") != 0) {
        return AMUSANT_NOT_FOUND;
    }
    if (src == AMUSANT_SRC_MUSE && !s->approved_for_muse) {
        return AMUSANT_DENIED;
    }
    *out = (amusant_nec_frame_t){0xE8, 0x3D, AMUSANT_NEC_STANDARD};
    if (s->damaged) {
        out->address = 0x1FF; /* invalid for a standard frame */
    }
    return AMUSANT_OK;
}

typedef struct {
    rig_t rig;
    amusant_broker_t b;
    fake_store_t store;
    reply_log_t log;
} brig_t;

static void brig_init(brig_t *t, bool remote)
{
    memset(t, 0, sizeof(*t));
    rig_init(&t->rig, true, true);
    t->store.exists = true;
    amusant_broker_init(&t->b, (amusant_lock_port_t){fl_lock, fl_unlock, &t->rig.broker_lock}, &t->rig.ir,
                        (amusant_record_port_t){fs_resolve, &t->store}, (amusant_broker_policy_t){remote});
}

static amusant_request_t req_send(brig_t *t, uint32_t id, amusant_source_t src)
{
    amusant_request_t r;
    memset(&r, 0, sizeof(r));
    r.id = id;
    r.source = src;
    r.kind = AMUSANT_ACT_IR_SEND;
    r.expires_ms = t->rig.hw.now + 5000;
    strcpy(r.arg.send.record_id, "tv.power");
    r.done = on_reply;
    r.done_ctx = &t->log;
    return r;
}

static amusant_request_t req_learn(brig_t *t, uint32_t id)
{
    amusant_request_t r;
    memset(&r, 0, sizeof(r));
    r.id = id;
    r.source = AMUSANT_SRC_LOCAL_UI;
    r.kind = AMUSANT_ACT_IR_LEARN;
    r.expires_ms = t->rig.hw.now + 5000;
    r.arg.learn.timeout_ms = 10000;
    r.done = on_reply;
    r.done_ctx = &t->log;
    return r;
}

static void drain(brig_t *t)
{
    for (int i = 0; i < 2000 && amusant_broker_step(&t->b, NULL); i++) {
        t->rig.hw.now += AMUSANT_BROKER_POLL_MS;
    }
}

static void test_broker_admission(void)
{
    brig_t t;
    brig_init(&t, false);
    amusant_request_t r = req_send(&t, 1, AMUSANT_SRC_LOCAL_UI);
    r.done = NULL;
    CHECK(amusant_broker_submit(&t.b, &r) == AMUSANT_INVALID);
    r = req_send(&t, 1, AMUSANT_SRC_MUSE); /* remote opt-in off (task 6 adds it) */
    CHECK(amusant_broker_submit(&t.b, &r) == AMUSANT_DENIED);
    r = req_send(&t, 1, AMUSANT_SRC_LOCAL_RULE); /* rules are G3 */
    CHECK(amusant_broker_submit(&t.b, &r) == AMUSANT_DENIED);
    r = req_learn(&t, 1);
    r.source = AMUSANT_SRC_MUSE; /* no remote learning */
    CHECK(amusant_broker_submit(&t.b, &r) == AMUSANT_DENIED);
    r = req_learn(&t, 1);
    r.arg.learn.timeout_ms = 60000;
    CHECK(amusant_broker_submit(&t.b, &r) == AMUSANT_INVALID);
    const char *bad_ids[] = {"", "has space", "x/../y", "0123456789012345678901234", "tv\npower"};
    for (size_t i = 0; i < sizeof(bad_ids) / sizeof(bad_ids[0]); i++) {
        r = req_send(&t, 1, AMUSANT_SRC_LOCAL_UI);
        strcpy(r.arg.send.record_id, "");
        strncat(r.arg.send.record_id, bad_ids[i], AMUSANT_RECORD_ID_MAX);
        if (strlen(bad_ids[i]) > AMUSANT_RECORD_ID_MAX) {
            memset(r.arg.send.record_id, 'a', sizeof(r.arg.send.record_id)); /* not NUL-terminated */
        }
        CHECK(amusant_broker_submit(&t.b, &r) == AMUSANT_INVALID);
    }
    CHECK(amusant_record_id_valid("tv.power") && amusant_record_id_valid("A-1_b.2") &&
          amusant_record_id_valid("012345678901234567890123") && !amusant_record_id_valid(NULL));
    r = req_send(&t, 1, AMUSANT_SRC_LOCAL_UI);
    r.arg.send.repeats = AMUSANT_NEC_MAX_REPEATS + 1;
    CHECK(amusant_broker_submit(&t.b, &r) == AMUSANT_INVALID);
    r = req_send(&t, 1, AMUSANT_SRC_LOCAL_UI);
    r.expires_ms = t.rig.hw.now; /* already expired */
    CHECK(amusant_broker_submit(&t.b, &r) == AMUSANT_TIMEOUT);
    r.expires_ms = t.rig.hw.now + AMUSANT_REQUEST_MAX_WINDOW_MS + 1;
    CHECK(amusant_broker_submit(&t.b, &r) == AMUSANT_INVALID);
    r.kind = (amusant_action_t)9;
    CHECK(amusant_broker_submit(&t.b, &r) == AMUSANT_INVALID);
    /* bounded queue and in-flight duplicate IDs */
    for (uint32_t id = 10; id < 10 + AMUSANT_BROKER_QUEUE_CAP; id++) {
        r = req_send(&t, id, AMUSANT_SRC_LOCAL_UI);
        CHECK(amusant_broker_submit(&t.b, &r) == AMUSANT_PENDING);
    }
    r = req_send(&t, 99, AMUSANT_SRC_LOCAL_UI);
    CHECK(amusant_broker_submit(&t.b, &r) == AMUSANT_BUSY);
    CHECK(t.b.count == AMUSANT_BROKER_QUEUE_CAP);
    CHECK(t.rig.hw.physical == 0 && t.log.total == 0); /* nothing ran, nothing replied yet */
    t.b.count = 0; /* drop the queue for the next check */
    r = req_send(&t, 5, AMUSANT_SRC_LOCAL_UI);
    CHECK(amusant_broker_submit(&t.b, &r) == AMUSANT_PENDING);
    CHECK(amusant_broker_submit(&t.b, &r) == AMUSANT_BUSY); /* same ID in flight */
    /* disabled feature */
    brig_t d;
    brig_init(&d, false);
    d.rig.ir.policy.enabled = false;
    r = req_send(&d, 1, AMUSANT_SRC_LOCAL_UI);
    CHECK(amusant_broker_submit(&d.b, &r) == AMUSANT_UNSUPPORTED);
    CHECK(d.rig.hw.physical == 0);
}

static void test_broker_execution(void)
{
    brig_t t;
    brig_init(&t, true);
    /* send, then a second within 1 s: rate-limited, one physical TX */
    amusant_request_t a = req_send(&t, 1, AMUSANT_SRC_LOCAL_UI), b2 = req_send(&t, 2, AMUSANT_SRC_BENCH);
    CHECK(amusant_broker_submit(&t.b, &a) == AMUSANT_PENDING && amusant_broker_submit(&t.b, &b2) == AMUSANT_PENDING);
    drain(&t);
    CHECK(t.log.last[1] == AMUSANT_SENT && t.log.last[2] == AMUSANT_BUSY && t.rig.hw.tx_sends == 1);
    t.rig.hw.now += AMUSANT_IR_MIN_INTERVAL_MS;
    amusant_request_t c = req_send(&t, 3, AMUSANT_SRC_LOCAL_UI);
    CHECK(amusant_broker_submit(&t.b, &c) == AMUSANT_PENDING);
    drain(&t);
    CHECK(t.log.last[3] == AMUSANT_SENT && t.rig.hw.tx_sends == 2);
    /* unknown, not approved for Muse, damaged: no TX */
    t.rig.hw.now += 5000;
    amusant_request_t m = req_send(&t, 4, AMUSANT_SRC_MUSE);
    CHECK(amusant_broker_submit(&t.b, &m) == AMUSANT_PENDING);
    amusant_request_t u = req_send(&t, 5, AMUSANT_SRC_LOCAL_UI);
    strcpy(u.arg.send.record_id, "unknown");
    CHECK(amusant_broker_submit(&t.b, &u) == AMUSANT_PENDING);
    drain(&t);
    CHECK(t.log.last[4] == AMUSANT_DENIED && t.log.last[5] == AMUSANT_NOT_FOUND);
    t.store.damaged = true;
    amusant_request_t dmg = req_send(&t, 6, AMUSANT_SRC_LOCAL_UI);
    CHECK(amusant_broker_submit(&t.b, &dmg) == AMUSANT_PENDING);
    drain(&t);
    CHECK(t.log.last[6] == AMUSANT_INVALID && t.rig.hw.tx_sends == 2);
    t.store.damaged = false;
    /* stale session: queued under generation 0, executed after a reconnect -> denied, no TX */
    t.store.approved_for_muse = true;
    amusant_request_t s = req_send(&t, 7, AMUSANT_SRC_MUSE);
    CHECK(amusant_broker_submit(&t.b, &s) == AMUSANT_PENDING);
    amusant_broker_session_changed(&t.b, 1);
    drain(&t);
    CHECK(t.log.last[7] == AMUSANT_DENIED && t.b.stats.stale == 1 && t.rig.hw.tx_sends == 2);
    s = req_send(&t, 8, AMUSANT_SRC_MUSE); /* old generation at submit: refused at once */
    CHECK(amusant_broker_submit(&t.b, &s) == AMUSANT_DENIED);
    s.session_gen = 1;
    CHECK(amusant_broker_submit(&t.b, &s) == AMUSANT_PENDING);
    drain(&t);
    CHECK(t.log.last[8] == AMUSANT_SENT && t.rig.hw.tx_sends == 3);
    /* a learn runs; a send queued behind it expires before it can start */
    t.rig.hw.now += 5000;
    amusant_request_t l = req_learn(&t, 9);
    amusant_request_t late = req_send(&t, 10, AMUSANT_SRC_LOCAL_UI);
    late.expires_ms = t.rig.hw.now + 500;
    CHECK(amusant_broker_submit(&t.b, &l) == AMUSANT_PENDING && amusant_broker_submit(&t.b, &late) == AMUSANT_PENDING);
    CHECK(amusant_broker_step(&t.b, NULL)); /* learn started */
    CHECK(amusant_ir_state(&t.rig.ir) == AMUSANT_IR_RX_LEARN);
    t.rig.hw.now += 1000;
    script(&t.rig.hw, g_vendor_words, 34);
    drain(&t);
    CHECK(t.log.last[9] == AMUSANT_OK && t.log.last[10] == AMUSANT_TIMEOUT && t.rig.hw.tx_sends == 3);
    /* cancel: a queued request and a running learn */
    amusant_request_t q1 = req_learn(&t, 11), q2 = req_send(&t, 12, AMUSANT_SRC_LOCAL_UI);
    CHECK(amusant_broker_submit(&t.b, &q1) == AMUSANT_PENDING && amusant_broker_submit(&t.b, &q2) == AMUSANT_PENDING);
    CHECK(amusant_broker_step(&t.b, NULL));
    CHECK(amusant_broker_cancel(&t.b, 12) == AMUSANT_OK && amusant_broker_cancel(&t.b, 11) == AMUSANT_OK);
    CHECK(amusant_broker_cancel(&t.b, 77) == AMUSANT_NOT_FOUND);
    drain(&t);
    CHECK(t.log.last[11] == AMUSANT_CANCELLED && t.log.last[12] == AMUSANT_CANCELLED && t.rig.hw.tx_sends == 3);
    for (int id = 1; id <= 12; id++) {
        CHECK(t.log.replies[id] == 1); /* exactly one reply each */
    }
    check_released(&t.rig);
    CHECK(!amusant_broker_busy(&t.b));
    CHECK(t.rig.broker_lock.locks == t.rig.broker_lock.unlocks);
}

/* Property 4 and bounded queue: for random interleavings of submits, steps,
 * cancels, clock jumps, session changes and injected faults, every accepted
 * request gets exactly one reply, rejected ones get none, the queue never
 * exceeds its cap, physical TX happens only for SENT/IO_ERROR/TIMEOUT
 * replies and never twice within AMUSANT_IR_MIN_INTERVAL_MS, and everything
 * is released at the end. */
static void test_broker_random_property(void)
{
    for (int run = 0; run < 200; run++) {
        brig_t t;
        brig_init(&t, (run & 1) != 0);
        t.store.approved_for_muse = (run & 2) != 0;
        int accepted[MAX_IDS] = {0};
        uint32_t next_id = 1;
        uint32_t last_tx_time = 0;
        int last_tx_count = 0;
        bool any_tx = false;
        for (int op = 0; op < 120 && next_id < MAX_IDS - 1; op++) {
            uint32_t k = rnd32() % 10;
            if (k < 4) {
                amusant_request_t r = (rnd32() % 4 == 0) ? req_learn(&t, next_id)
                                                         : req_send(&t, next_id, (amusant_source_t)(rnd32() % 4));
                r.session_gen = rnd32() % 2;
                if (rnd32() % 5 == 0) {
                    r.expires_ms = t.rig.hw.now + rnd_range(1, 300);
                }
                if (amusant_broker_submit(&t.b, &r) == AMUSANT_PENDING) {
                    accepted[next_id] = 1;
                }
                next_id++;
            } else if (k < 8) {
                amusant_broker_step(&t.b, NULL);
            } else if (k == 8) {
                t.rig.hw.now += rnd_range(1, 1500);
                if (rnd32() % 3 == 0) {
                    script(&t.rig.hw, (rnd32() & 1) ? g_vendor_words : g_noise_words, (rnd32() & 1) ? 34 : 5);
                    if (t.rig.hw.cap_count >= 19) {
                        t.rig.hw.cap_count = t.rig.hw.cap_next = 0;
                    }
                }
            } else {
                switch (rnd32() % 4) {
                case 0: amusant_broker_cancel(&t.b, rnd_range(1, next_id)); break;
                case 1: amusant_broker_session_changed(&t.b, rnd32() % 2); break;
                case 2: t.rig.hw.fail_at = (int)rnd_range(F_NONE, F_TX_SEND); t.rig.hw.fail_status = AMUSANT_IO_ERROR; break;
                default: t.rig.hw.fail_at = F_NONE; break;
                }
            }
            CHECK(t.b.count <= AMUSANT_BROKER_QUEUE_CAP);
            if (t.rig.hw.tx_sends != last_tx_count) {
                CHECK(t.rig.hw.tx_sends == last_tx_count + 1);
                if (any_tx) {
                    CHECK(t.rig.hw.now - last_tx_time >= AMUSANT_IR_MIN_INTERVAL_MS);
                }
                any_tx = true;
                last_tx_time = t.rig.hw.now;
                last_tx_count = t.rig.hw.tx_sends;
            }
        }
        t.rig.hw.fail_at = F_NONE;
        t.rig.hw.now += 20000; /* lets any learn time out */
        drain(&t);
        int physical_results = 0;
        for (uint32_t id = 1; id < next_id; id++) {
            CHECK(t.log.replies[id] == accepted[id]);
            if (accepted[id] && (t.log.last[id] == AMUSANT_SENT || t.log.last[id] == AMUSANT_IO_ERROR ||
                                 t.log.last[id] == AMUSANT_TIMEOUT)) {
                physical_results++;
            }
        }
        CHECK(t.rig.hw.tx_sends <= physical_results);
        check_released(&t.rig);
        CHECK(!amusant_broker_busy(&t.b));
    }
}

/* ======================================================================= release failures (round 1: R1-1, R1-2) */

/* R1-1 (service side): a rail release that fails keeps the transaction's rail bit and its RAIL_5V lease, never
 * clears the claim early, and is retried (next admit, or the explicit retry) without a second release. */
static void test_rail_release_failure_is_retried(void)
{
    amusant_nec_frame_t f = {0xE8, 0x3D, AMUSANT_NEC_STANDARD};
    rig_t r;
    rig_init(&r, true, true);
    r.hw.rail_release_fail = 3;
    CHECK(amusant_ir_send(&r.ir, &f, 0) == AMUSANT_SENT); /* the send itself was fine */
    CHECK(r.hw.rail_on && r.hw.rail_release_calls == 1 && r.hw.rail_release == 0);
    CHECK(amusant_ir_release_pending(&r.ir) && r.ir.have == (AMUSANT_IR_HAVE_RAIL | AMUSANT_IR_HAVE_LEASES));
    CHECK(r.leases.held == AMUSANT_LEASE_RAIL_5V); /* TX lease released, the rail lease stays with the live rail */
    CHECK(r.hw.tx_close == 1 && !r.hw.tx_is_open);
    int claims = r.hw.rail_claim, sends = r.hw.tx_sends;
    /* the next operation retries first; it fails again: BUSY, no new claim, no transmission */
    CHECK(amusant_ir_send(&r.ir, &f, 0) == AMUSANT_BUSY);
    CHECK(r.hw.rail_release_calls == 2 && r.hw.rail_claim == claims && r.hw.tx_sends == sends && r.hw.rail_on);
    CHECK(amusant_ir_learn_begin(&r.ir, 5000) == AMUSANT_BUSY && r.hw.rail_release_calls == 3);
    /* the third attempt succeeds, then the operation itself goes through */
    CHECK(amusant_ir_send(&r.ir, &f, 0) == AMUSANT_SENT);
    CHECK(r.hw.rail_release_calls == 5 && r.hw.rail_release == 2 && r.hw.rail_claim == 2 && r.hw.tx_sends == 2);
    check_released(&r);
    /* explicit retry: one release, then nothing is left to do (no double release) */
    rig_init(&r, true, true);
    r.hw.rail_release_fail = 1;
    CHECK(amusant_ir_send(&r.ir, &f, 0) == AMUSANT_SENT && amusant_ir_release_pending(&r.ir));
    CHECK(amusant_ir_retry_release(&r.ir) == AMUSANT_OK);
    CHECK(!amusant_ir_release_pending(&r.ir) && !r.hw.rail_on && r.hw.rail_release_calls == 2);
    CHECK(amusant_ir_retry_release(&r.ir) == AMUSANT_OK && r.hw.rail_release_calls == 2);
    check_released(&r);
    /* a learn that ends with a failing rail release: closed channel, amp restored, rail kept for the retry */
    rig_init(&r, true, true);
    CHECK(amusant_ir_learn_begin(&r.ir, 5000) == AMUSANT_PENDING);
    r.hw.rail_release_fail = 1;
    amusant_ir_cancel(&r.ir);
    CHECK(amusant_ir_learn_poll(&r.ir, NULL) == AMUSANT_CANCELLED);
    CHECK(r.hw.rx_close == 1 && r.hw.audio_end == 1 && r.hw.rail_on && amusant_ir_release_pending(&r.ir));
    CHECK(r.leases.held == AMUSANT_LEASE_RAIL_5V && amusant_ir_state(&r.ir) == AMUSANT_IR_OFF);
    amusant_ir_cancel(&r.ir); /* idle: no effect on the pending release */
    CHECK(amusant_ir_retry_release(&r.ir) == AMUSANT_OK);
    CHECK(r.hw.rx_close == 1 && r.hw.audio_end == 1 && r.hw.rail_release == 1);
    check_released(&r);
}

/* R1-2: a lease release whose lock times out keeps the lease marked (no permanent BUSY, no loss, no double free):
 * the next cleanup/admit releases it by the return value. */
static void test_lease_release_lock_failure_recovers(void)
{
    amusant_nec_frame_t f = {0xE8, 0x3D, AMUSANT_NEC_STANDARD};
    rig_t r;
    rig_init(&r, true, true);
    r.lease_lock.skip = 1; /* admit's lease_try takes the lock; the release is the next lock call and fails */
    r.lease_lock.fail_next = 1;
    CHECK(amusant_ir_send(&r.ir, &f, 0) == AMUSANT_SENT);
    CHECK(r.hw.rail_release == 1 && !r.hw.rail_on); /* the physical side was released */
    CHECK(r.leases.held == (AMUSANT_LEASE_IR_TX | AMUSANT_LEASE_RAIL_5V)); /* the lease is still ours, marked */
    CHECK(amusant_ir_release_pending(&r.ir) && r.ir.have == AMUSANT_IR_HAVE_LEASES);
    CHECK(r.ir.lease_mask == (AMUSANT_LEASE_IR_TX | AMUSANT_LEASE_RAIL_5V));
    /* not BUSY forever: the next operation first releases it (lock available again), then runs */
    CHECK(amusant_ir_send(&r.ir, &f, 0) == AMUSANT_SENT);
    CHECK(r.hw.tx_sends == 2 && r.hw.rail_claim == 2 && r.hw.rail_release == 2);
    check_released(&r);
    /* the lock keeps failing: still BUSY, no hardware touched, nothing double-freed; then it recovers */
    rig_init(&r, true, true);
    r.lease_lock.skip = 1;
    r.lease_lock.fail_next = 3;
    CHECK(amusant_ir_send(&r.ir, &f, 0) == AMUSANT_SENT && amusant_ir_release_pending(&r.ir));
    int physical = r.hw.physical;
    CHECK(amusant_ir_send(&r.ir, &f, 0) == AMUSANT_BUSY && amusant_ir_learn_begin(&r.ir, 5000) == AMUSANT_BUSY);
    CHECK(r.hw.physical == physical && r.leases.held == (AMUSANT_LEASE_IR_TX | AMUSANT_LEASE_RAIL_5V));
    CHECK(amusant_ir_retry_release(&r.ir) == AMUSANT_OK && r.leases.held == 0);
    CHECK(amusant_ir_retry_release(&r.ir) == AMUSANT_OK && r.hw.physical == physical);
    check_released(&r);
    /* a learn: same, through the explicit retry */
    rig_init(&r, true, true);
    CHECK(amusant_ir_learn_begin(&r.ir, 5000) == AMUSANT_PENDING);
    r.lease_lock.fail_next = 1;
    amusant_ir_cancel(&r.ir);
    CHECK(amusant_ir_learn_poll(&r.ir, NULL) == AMUSANT_CANCELLED);
    CHECK(amusant_ir_release_pending(&r.ir) && r.leases.held != 0 && r.hw.rail_release == 1 && r.hw.audio_end == 1);
    CHECK(amusant_ir_retry_release(&r.ir) == AMUSANT_OK);
    check_released(&r);
    /* both fail at once: the rail lease stays until the rail is off, the others go; then everything clears */
    rig_init(&r, true, true);
    r.lease_lock.skip = 1;
    r.lease_lock.fail_next = 1;
    r.hw.rail_release_fail = 1;
    CHECK(amusant_ir_send(&r.ir, &f, 0) == AMUSANT_SENT);
    CHECK(r.hw.rail_on && r.leases.held == (AMUSANT_LEASE_IR_TX | AMUSANT_LEASE_RAIL_5V));
    CHECK(amusant_ir_retry_release(&r.ir) == AMUSANT_OK);
    check_released(&r);
}

/* The broker's bounded idle retry of a release the IR service left pending (R1-1, R1-2), and its locked clear of the
 * active slot (should-fix: no unlocked write when the lock cannot be taken). */
static void test_broker_release_retry_and_locked_active_clear(void)
{
    brig_t t;
    brig_init(&t, true);
    amusant_request_t a = req_send(&t, 1, AMUSANT_SRC_LOCAL_UI);
    t.rig.hw.rail_release_fail = 2;
    CHECK(amusant_broker_submit(&t.b, &a) == AMUSANT_PENDING);
    uint32_t wait = 0;
    CHECK(amusant_broker_step(&t.b, &wait));                          /* the send ran; its release failed */
    CHECK(t.log.last[1] == AMUSANT_SENT && amusant_ir_release_pending(&t.rig.ir));
    CHECK(wait == AMUSANT_BROKER_RELEASE_RETRY_MS && amusant_broker_busy(&t.b)); /* a retry is scheduled */
    drain(&t);                                                        /* retries 1 (fails) and 2 (succeeds) */
    CHECK(!amusant_ir_release_pending(&t.rig.ir) && t.rig.hw.rail_release_calls == 3 && t.log.replies[1] == 1);
    check_released(&t.rig);
    CHECK(!amusant_broker_busy(&t.b) && t.b.release_retries == 0);
    /* a release that never succeeds: the retries are bounded, the worker is not kept awake, the next send retries */
    t.rig.hw.now += AMUSANT_IR_MIN_INTERVAL_MS;
    t.rig.hw.rail_release_fail = 1000;
    amusant_request_t b2 = req_send(&t, 2, AMUSANT_SRC_LOCAL_UI);
    CHECK(amusant_broker_submit(&t.b, &b2) == AMUSANT_PENDING);
    int calls = t.rig.hw.rail_release_calls;
    drain(&t);
    CHECK(t.rig.hw.rail_release_calls == calls + 1 + (int)AMUSANT_BROKER_RELEASE_RETRIES);
    CHECK(amusant_ir_release_pending(&t.rig.ir) && !amusant_broker_busy(&t.b) && !amusant_broker_step(&t.b, NULL));
    CHECK(t.rig.hw.rail_release_calls == calls + 1 + (int)AMUSANT_BROKER_RELEASE_RETRIES); /* no further attempts */
    t.rig.hw.rail_release_fail = 0;
    t.rig.hw.now += AMUSANT_IR_MIN_INTERVAL_MS;
    amusant_request_t c = req_send(&t, 3, AMUSANT_SRC_LOCAL_UI);
    CHECK(amusant_broker_submit(&t.b, &c) == AMUSANT_PENDING);
    drain(&t);
    CHECK(t.log.last[3] == AMUSANT_SENT && t.log.replies[3] == 1 && !amusant_ir_release_pending(&t.rig.ir));
    check_released(&t.rig);
    CHECK(t.rig.broker_lock.locks == t.rig.broker_lock.unlocks);

    /* active clear: the broker lock fails when the finished learn is to be cleared */
    brig_t u;
    brig_init(&u, true);
    amusant_request_t l = req_learn(&u, 9);
    CHECK(amusant_broker_submit(&u.b, &l) == AMUSANT_PENDING);
    CHECK(amusant_broker_step(&u.b, NULL) && u.b.has_active);
    script(&u.rig.hw, g_vendor_words, 34);
    u.rig.hw.now += 100;
    u.rig.broker_lock.fail_next = 2;
    CHECK(amusant_broker_step(&u.b, &wait) && wait == AMUSANT_BROKER_POLL_MS);
    CHECK(u.b.has_active && u.b.fin_pending && u.log.replies[9] == 0); /* kept, not cleared without the lock */
    check_released(&u.rig);                                           /* the learn itself is finished and released */
    CHECK(amusant_broker_cancel(&u.b, 9) == AMUSANT_BUSY);            /* second failing lock: cancel gets BUSY */
    CHECK(amusant_broker_cancel(&u.b, 9) == AMUSANT_OK);              /* a cancel racing the finish is harmless */
    CHECK(!amusant_broker_step(&u.b, NULL));                          /* lock back: cleared under it, one reply */
    CHECK(!u.b.has_active && !u.b.fin_pending && u.log.replies[9] == 1 && u.log.last[9] == AMUSANT_OK);
    CHECK(u.rig.broker_lock.locks == u.rig.broker_lock.unlocks);
    check_released(&u.rig);
}

/* ======================================================================= record resolvers (round 1: R1-3) */

typedef struct {
    int id, calls;
    amusant_records_t *t;
    amusant_record_port_t add_on_call; /* registered from inside the resolver, when set */
} rec_ctx_t;

typedef struct {
    int held, locks, fail_next;
} rec_lock_t;

static bool rl_lock(void *ctx)
{
    rec_lock_t *l = ctx;
    if (l->fail_next > 0) {
        l->fail_next--;
        return false;
    }
    CHECK(!l->held); /* never taken twice: not re-entered, not held across a resolver call */
    l->held = 1;
    l->locks++;
    return true;
}
static void rl_unlock(void *ctx)
{
    rec_lock_t *l = ctx;
    CHECK(l->held);
    l->held = 0;
}

/* Every resolver answers only for the context it was registered with: a torn (function, context) pair would show. */
static amusant_status_t rec_answer(int want_id, void *ctx, const char *id, amusant_nec_frame_t *out)
{
    rec_ctx_t *c = ctx;
    CHECK(c != NULL && c->id == want_id);
    c->calls++;
    if (c->t && c->t->lk.ctx) {
        CHECK(!((rec_lock_t *)c->t->lk.ctx)->held); /* called without the table lock */
    }
    if (c->add_on_call.resolve) {
        CHECK(amusant_records_add(c->t, c->add_on_call)); /* a resolver may register another one */
        c->add_on_call.resolve = NULL;
    }
    if (strcmp(id, c->id == 1 ? "one" : c->id == 2 ? "two" : "three") != 0) {
        return AMUSANT_NOT_FOUND;
    }
    *out = (amusant_nec_frame_t){(uint16_t)c->id, 1, AMUSANT_NEC_STANDARD};
    return AMUSANT_OK;
}
static amusant_status_t rec_one(void *ctx, const char *id, amusant_source_t s, amusant_nec_frame_t *out)
{
    (void)s;
    return rec_answer(1, ctx, id, out);
}
static amusant_status_t rec_two(void *ctx, const char *id, amusant_source_t s, amusant_nec_frame_t *out)
{
    (void)s;
    return rec_answer(2, ctx, id, out);
}
static amusant_status_t rec_three(void *ctx, const char *id, amusant_source_t s, amusant_nec_frame_t *out)
{
    (void)s;
    return rec_answer(3, ctx, id, out);
}

static void test_record_table_pairs_function_and_context(void)
{
    rec_lock_t lk = {0};
    amusant_records_t t;
    amusant_records_init(&t, (amusant_lock_port_t){rl_lock, rl_unlock, &lk});
    rec_ctx_t c1 = {1, 0, &t, {0}}, c2 = {2, 0, &t, {0}}, c3 = {3, 0, &t, {0}}, c3b = {3, 0, &t, {0}};
    amusant_nec_frame_t f;
    CHECK(amusant_records_resolve(&t, "one", AMUSANT_SRC_LOCAL_UI, &f) == AMUSANT_NOT_FOUND); /* empty table */
    CHECK(amusant_records_add(&t, (amusant_record_port_t){rec_one, &c1}));
    CHECK(amusant_records_add(&t, (amusant_record_port_t){rec_one, &c1})); /* idempotent: still one slot */
    CHECK(amusant_records_add(&t, (amusant_record_port_t){rec_two, &c2}));
    CHECK(amusant_records_add(&t, (amusant_record_port_t){rec_three, &c3}));
    CHECK(!amusant_records_add(&t, (amusant_record_port_t){rec_three, &c3b})); /* full: same function, other context */
    CHECK(!amusant_records_add(&t, (amusant_record_port_t){NULL, NULL}));
    CHECK(amusant_records_resolve(&t, "two", AMUSANT_SRC_LOCAL_UI, &f) == AMUSANT_OK && f.address == 2);
    CHECK(amusant_records_resolve(&t, "three", AMUSANT_SRC_LOCAL_UI, &f) == AMUSANT_OK && f.address == 3);
    CHECK(amusant_records_resolve(&t, "none", AMUSANT_SRC_LOCAL_UI, &f) == AMUSANT_NOT_FOUND);
    CHECK(c1.calls == 3 && c2.calls == 3 && c3.calls == 2 && c3b.calls == 0); /* in registration order, first answer wins */
    CHECK(lk.held == 0 && lk.locks > 0);
    /* a registration made from inside a lookup: no deadlock, the lookup in flight uses its snapshot, the next sees it */
    amusant_records_init(&t, (amusant_lock_port_t){rl_lock, rl_unlock, &lk});
    rec_ctx_t d1 = {1, 0, &t, {rec_three, &c3}};
    CHECK(amusant_records_add(&t, (amusant_record_port_t){rec_one, &d1}));
    c3.calls = 0;
    CHECK(amusant_records_resolve(&t, "three", AMUSANT_SRC_LOCAL_UI, &f) == AMUSANT_NOT_FOUND && c3.calls == 0);
    CHECK(amusant_records_resolve(&t, "three", AMUSANT_SRC_LOCAL_UI, &f) == AMUSANT_OK && f.address == 3);
    /* the broker sees one resolver (the table) */
    amusant_record_port_t as_port = {amusant_records_resolve, &t};
    CHECK(as_port.resolve(as_port.ctx, "three", AMUSANT_SRC_BENCH, &f) == AMUSANT_OK);
    /* a lock that cannot be taken: nothing is registered or resolved */
    lk.fail_next = 1;
    CHECK(!amusant_records_add(&t, (amusant_record_port_t){rec_two, &c2}));
    lk.fail_next = 1;
    CHECK(amusant_records_resolve(&t, "three", AMUSANT_SRC_BENCH, &f) == AMUSANT_BUSY);
    CHECK(lk.held == 0);
}

/* ======================================================================= per-learn summary (rx3) */

/* The rx2 summary was printed from the bench word's reply only, so a learn started from the Tools menu (the owner's
 * path on the device) never printed it. Now the IR service calls the rx_summary hook once per learn, whatever the
 * source, after everything was released, without the decoded frame. Driven here through the real Tools UI, the
 * real broker and the real IR service; only the hardware port is fake. */
typedef struct {
    int calls;
    amusant_status_t last;
    uint16_t rejected;
    bool frame_seen, released;
} sum_rec_t;
static sum_rec_t g_sum;

static void rec_summary(void *ctx, const amusant_ir_learn_result_t *res)
{
    fake_hw_t *h = ctx;
    g_sum.released = !h->rx_is_open && !h->rail_on && !h->amp_excluded;
    g_sum.calls++;
    g_sum.last = res->status;
    g_sum.rejected = res->rejected;
    g_sum.frame_seen = g_sum.frame_seen || res->frame.address || res->frame.command;
}

typedef struct {
    brig_t t;
    amusant_tools_t tools;
    uint32_t next_id;
} ui_rig_t;

static amusant_status_t ui_submit(void *ctx, const amusant_request_t *req)
{
    return amusant_broker_submit(&((ui_rig_t *)ctx)->t.b, req);
}
static amusant_status_t ui_cancel(void *ctx, uint32_t id)
{
    return amusant_broker_cancel(&((ui_rig_t *)ctx)->t.b, id);
}
static amusant_status_t ui_store_submit(void *ctx, const amusant_store_job_t *job)
{
    (void)ctx;
    (void)job;
    return AMUSANT_BUSY; /* never asked: the list below reports a loaded, empty store */
}
static size_t ui_list(void *ctx, amusant_store_entry_t *out, size_t cap, amusant_store_state_t *state)
{
    (void)ctx;
    (void)out;
    (void)cap;
    *state = AMUSANT_STORE_READY;
    return 0;
}
static uint32_t ui_now(void *ctx)
{
    return ((ui_rig_t *)ctx)->t.rig.hw.now;
}
static void ui_done(void *ctx, const amusant_reply_t *r)
{
    amusant_tools_ir_result(&((ui_rig_t *)ctx)->tools, r);
}

/* Tools opened from the menu, IR remote, Learn new: as the owner does it on the device. */
static void ui_start_learn(ui_rig_t *u)
{
    const amusant_tools_port_t port = {.ir_submit = ui_submit, .ir_cancel = ui_cancel, .store_submit = ui_store_submit,
                                       .store_list = ui_list, .now_ms = ui_now, .ir_done = ui_done, .ir_done_ctx = u,
                                       .ctx = u};
    amusant_tools_open(&u->tools, &port, u->next_id);
    u->next_id += 50;
    CHECK(u->tools.screen == AMUSANT_TOOLS_HOME);
    CHECK(amusant_tools_key(&u->tools, AMUSANT_TOOLS_KEY_SELECT)); /* IR remote */
    CHECK(u->tools.screen == AMUSANT_TOOLS_IR_LIST);
    u->tools.cursor = 0;
    CHECK(amusant_tools_key(&u->tools, AMUSANT_TOOLS_KEY_SELECT)); /* Learn new */
    CHECK(u->tools.screen == AMUSANT_TOOLS_LEARNING);
}

static void test_summary_once_per_learn_from_the_ui(void)
{
    static ui_rig_t u; /* large: off the stack */
    memset(&u, 0, sizeof(u));
    memset(&g_sum, 0, sizeof(g_sum));
    brig_init(&u.t, false);
    u.t.rig.ir.port.rx_summary = rec_summary;
    u.next_id = 1;
    /* 1. a frame */
    ui_start_learn(&u);
    CHECK(amusant_broker_step(&u.t.b, NULL)); /* learn started */
    CHECK(g_sum.calls == 0);                  /* nothing before the learn ends */
    script(&u.t.rig.hw, g_vendor_words, 34);
    drain(&u.t);
    CHECK(g_sum.calls == 1 && g_sum.last == AMUSANT_OK && g_sum.released && !g_sum.frame_seen);
    CHECK(u.tools.screen == AMUSANT_TOOLS_PREVIEW);
    /* 2. noise only, then the 10 s timeout */
    ui_start_learn(&u);
    script(&u.t.rig.hw, g_noise_words, 5);
    script(&u.t.rig.hw, g_noise_words, 5);
    drain(&u.t);
    CHECK(g_sum.calls == 2 && g_sum.last == AMUSANT_TIMEOUT && g_sum.rejected == 2 && g_sum.released);
    /* 3. the owner cancels from the screen */
    ui_start_learn(&u);
    CHECK(amusant_broker_step(&u.t.b, NULL));
    CHECK(amusant_tools_key(&u.tools, AMUSANT_TOOLS_KEY_SELECT)); /* Cancel */
    drain(&u.t);
    CHECK(g_sum.calls == 3 && g_sum.last == AMUSANT_CANCELLED && g_sum.released);
    /* 4. the start fails (EXT_5V refused): still exactly one summary */
    u.t.rig.hw.fail_at = F_RAIL;
    u.t.rig.hw.fail_status = AMUSANT_DENIED;
    ui_start_learn(&u);
    drain(&u.t);
    CHECK(g_sum.calls == 4 && g_sum.last == AMUSANT_DENIED && g_sum.released);
    u.t.rig.hw.fail_at = F_NONE;
    /* 5. a send is not a learn: no summary; 6. a bench-word learn: one */
    u.t.rig.hw.now += AMUSANT_IR_MIN_INTERVAL_MS;
    amusant_request_t s = req_send(&u.t, 400, AMUSANT_SRC_BENCH);
    CHECK(amusant_broker_submit(&u.t.b, &s) == AMUSANT_PENDING);
    drain(&u.t);
    CHECK(g_sum.calls == 4 && u.t.log.last[400] == AMUSANT_SENT);
    amusant_request_t l = req_learn(&u.t, 401);
    l.source = AMUSANT_SRC_BENCH;
    CHECK(amusant_broker_submit(&u.t.b, &l) == AMUSANT_PENDING);
    CHECK(amusant_broker_step(&u.t.b, NULL));
    script(&u.t.rig.hw, g_vendor_words, 34);
    drain(&u.t);
    CHECK(g_sum.calls == 5 && g_sum.last == AMUSANT_OK && u.t.log.replies[401] == 1);
    check_released(&u.t.rig);
}

static void test_sizes_are_bounded(void)
{
    /* Fixed-size state, no allocation anywhere in the pure core. */
    printf("sizeof: broker %u B, ir %u B, leases %u B, request %u B\n", (unsigned)sizeof(amusant_broker_t),
           (unsigned)sizeof(amusant_ir_t), (unsigned)sizeof(amusant_lease_mgr_t), (unsigned)sizeof(amusant_request_t));
    CHECK(sizeof(amusant_broker_t) < 1024);
    CHECK(sizeof(amusant_ir_t) < 256);
    CHECK(strcmp(amusant_status_name(AMUSANT_PREEMPTED), "preempted") == 0);
    CHECK(strcmp(amusant_status_name((amusant_status_t)-1), "invalid") == 0);
    CHECK(strcmp(amusant_ir_state_name(AMUSANT_IR_RX_LEARN), "rx_learn") == 0);
    CHECK(amusant_time_reached(5, 0xFFFFFFF0u) && !amusant_time_reached(0xFFFFFFF0u, 5));
}

static int g_tests;
#define RUN(fn)  \
    do {         \
        g_tests++; \
        fn();    \
    } while (0)

int main(void)
{
    init_fixtures();
    RUN(test_vendor_capture);
    RUN(test_round_trip_property);
    RUN(test_tx_words_property);
    RUN(test_malformed);
    RUN(test_noise_property);
    RUN(test_fingerprint);
    RUN(test_leases);
    RUN(test_rx_hardware_shapes);
    RUN(test_rx_diag_hook);
    RUN(test_summary_once_per_learn_from_the_ui);
    RUN(test_learn_happy_path);
    RUN(test_learn_terminal_paths);
    RUN(test_failure_injection);
    RUN(test_denied_paths_make_no_physical_call);
    RUN(test_contention);
    RUN(test_broker_admission);
    RUN(test_broker_execution);
    RUN(test_broker_random_property);
    RUN(test_rail_release_failure_is_retried);
    RUN(test_lease_release_lock_failure_recovers);
    RUN(test_broker_release_retry_and_locked_active_clear);
    RUN(test_record_table_pairs_function_and_context);
    RUN(test_sizes_are_bounded);
    /* the count is counted, not typed */
    printf("amusant_ir_test: %d test functions, %d checks, %d failures\n", g_tests, g_checks, g_failures);
    return g_failures ? 1 : 0;
}

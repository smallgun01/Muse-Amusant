/*
 * Amusant v2: IR NEC service state machine (host-testable, no ESP-IDF).
 * Compiled only with CONFIG_AMUSANT_IR (components/amusant/CMakeLists.txt).
 */
#include "amusant_ir.h"

#include <string.h>

#define LEARN_LEASES (AMUSANT_LEASE_IR_RX | AMUSANT_LEASE_RAIL_5V | AMUSANT_LEASE_AUDIO_EXCL)
#define SEND_LEASES (AMUSANT_LEASE_IR_TX | AMUSANT_LEASE_RAIL_5V)
#if CONFIG_AMUSANT_IR_EXT_RX
#define EXT_LEARN_LEASES (AMUSANT_LEASE_IR_RX | AMUSANT_LEASE_AUDIO_EXCL) /* no RAIL_5V: the module is fed from 3V3_L2 */
#endif
#if AMUSANT_IR_SENDCAP
#define SENDCAP_LEASES (SEND_LEASES | AMUSANT_LEASE_IR_RX | AMUSANT_LEASE_AUDIO_EXCL) /* the send's leases plus the external receiver's */
#endif

void amusant_ir_init(amusant_ir_t *ir, const amusant_ir_port_t *port, amusant_lease_mgr_t *leases,
                     amusant_ir_policy_t policy)
{
    memset(ir, 0, sizeof(*ir));
    ir->port = *port;
    ir->leases = leases;
    ir->policy = policy;
    ir->state = AMUSANT_IR_OFF;
    ir->last_reject = AMUSANT_NEC_OK;
}

amusant_ir_state_t amusant_ir_state(const amusant_ir_t *ir)
{
    return ir->state;
}

const char *amusant_ir_state_name(amusant_ir_state_t s)
{
    switch (s) {
    case AMUSANT_IR_OFF: return "off";
    case AMUSANT_IR_ACQUIRING: return "acquiring";
    case AMUSANT_IR_RX_LEARN: return "rx_learn";
    case AMUSANT_IR_TX_SEND: return "tx_send";
    case AMUSANT_IR_CLEANUP: return "cleanup";
    }
    return "invalid";
}

/* Undo what was acquired, newest first, each step exactly once. Never touches
 * a resource this transaction did not acquire.
 *
 * A step that can fail clears its HAVE_* bit only when it succeeded: the rail
 * release (the board keeps the claim and the rail may still be on) and the
 * lease release (the lock could not be taken). A failed step stays pending
 * with the service in OFF: the next admit() or amusant_ir_retry_release()
 * runs it again, so a transient failure is never turned into a permanent
 * BUSY or a lost rail claim, and a step that succeeded never runs twice.
 * While the rail release is pending its RAIL_5V lease stays held too. */
static void cleanup(amusant_ir_t *ir)
{
    ir->state = AMUSANT_IR_CLEANUP;
    if (ir->have & AMUSANT_IR_HAVE_RX) {
        ir->have &= ~(uint32_t)AMUSANT_IR_HAVE_RX;
        ir->port.rx_close(ir->port.ctx);
    }
    if (ir->have & AMUSANT_IR_HAVE_TX) {
        ir->have &= ~(uint32_t)AMUSANT_IR_HAVE_TX;
        ir->port.tx_close(ir->port.ctx);
    }
    if (ir->have & AMUSANT_IR_HAVE_RAIL) {
        if (ir->port.rail_release(ir->port.ctx) == AMUSANT_OK) {
            ir->have &= ~(uint32_t)AMUSANT_IR_HAVE_RAIL;
        }
    }
    if (ir->have & AMUSANT_IR_HAVE_AUDIO) {
        ir->have &= ~(uint32_t)AMUSANT_IR_HAVE_AUDIO;
        ir->port.audio_excl_end(ir->port.ctx);
    }
    if (ir->have & AMUSANT_IR_HAVE_LEASES) {
        uint32_t want = ir->lease_mask;
        if (ir->have & AMUSANT_IR_HAVE_RAIL) {
            want &= ~(uint32_t)AMUSANT_LEASE_RAIL_5V; /* the rail may still be on: nobody else may take it */
        }
        uint32_t released = want ? amusant_lease_release(ir->leases, want, AMUSANT_OWNER_IR) : 0;
        ir->lease_mask &= ~released;
        if (ir->lease_mask == 0) {
            ir->have &= ~(uint32_t)AMUSANT_IR_HAVE_LEASES;
        }
    }
    ir->cancel = false;
    ir->dump = false;
#if CONFIG_AMUSANT_IR_EXT_RX
    ir->ext = false;
#endif
    ir->state = AMUSANT_IR_OFF;
}

bool amusant_ir_release_pending(const amusant_ir_t *ir)
{
    return ir->state == AMUSANT_IR_OFF && ir->have != 0;
}

amusant_status_t amusant_ir_retry_release(amusant_ir_t *ir)
{
    if (ir->state != AMUSANT_IR_OFF) {
        return AMUSANT_BUSY;
    }
    if (ir->have) {
        cleanup(ir);
    }
    return ir->have ? AMUSANT_BUSY : AMUSANT_OK;
}

/* Gates that need no hardware: checked before any port call. */
static amusant_status_t admit(amusant_ir_t *ir, uint32_t lease_mask)
{
    if (!ir->policy.enabled) {
        return AMUSANT_UNSUPPORTED;
    }
    if (!ir->policy.rail_allowed) {
        return AMUSANT_DENIED; /* IR needs EXT_5V; the owner has not confirmed a safe topology */
    }
    if (ir->state != AMUSANT_IR_OFF) {
        return AMUSANT_BUSY;
    }
    if (ir->have && amusant_ir_retry_release(ir) != AMUSANT_OK) {
        return AMUSANT_BUSY; /* a release of the previous transaction is still pending: retried, never forgotten */
    }
    if (!amusant_lease_try(ir->leases, lease_mask, AMUSANT_OWNER_IR)) {
        return AMUSANT_BUSY;
    }
    ir->lease_mask = lease_mask;
    ir->have = AMUSANT_IR_HAVE_LEASES;
    ir->state = AMUSANT_IR_ACQUIRING;
    ir->cancel = false;
    ir->dump = false;
#if CONFIG_AMUSANT_IR_EXT_RX
    ir->ext = false;
#endif
    return AMUSANT_OK;
}

static amusant_status_t fail(amusant_ir_t *ir, amusant_status_t st)
{
    cleanup(ir);
    return st;
}

/* The one bench summary of a learn, after everything was released (the hook reads the close-time samples). */
static void learn_summary(amusant_ir_t *ir, const amusant_ir_learn_result_t *res)
{
    if (ir->port.rx_summary) {
        ir->port.rx_summary(ir->port.ctx, res);
    }
}

/* A learn that failed while acquiring (after admit): released, then summarized like any other learn. */
static amusant_status_t learn_fail(amusant_ir_t *ir, amusant_status_t st)
{
#if CONFIG_AMUSANT_IR_EXT_RX
    const bool ext = ir->ext; /* cleanup clears it */
#endif
    cleanup(ir);
    amusant_ir_learn_result_t res;
    memset(&res, 0, sizeof(res));
#if CONFIG_AMUSANT_IR_EXT_RX
    res.ext = ext;
#endif
    res.status = st;
    res.last_reject = AMUSANT_NEC_OK;
    learn_summary(ir, &res);
    return st;
}

amusant_status_t amusant_ir_learn_begin(amusant_ir_t *ir, uint32_t timeout_ms)
{
    if (timeout_ms < AMUSANT_IR_LEARN_TIMEOUT_MIN_MS || timeout_ms > AMUSANT_IR_LEARN_TIMEOUT_MAX_MS) {
        return AMUSANT_INVALID;
    }
    amusant_status_t st = admit(ir, LEARN_LEASES);
    if (st != AMUSANT_OK) {
        return st;
    }
    ir->rejected = 0;
    ir->last_reject = AMUSANT_NEC_OK;
    /* The amp must be off during RX (vendor note); audio that is playing wins. */
    st = ir->port.audio_excl_begin(ir->port.ctx, &ir->audio_epoch);
    if (st != AMUSANT_OK) {
        return learn_fail(ir, st);
    }
    ir->have |= AMUSANT_IR_HAVE_AUDIO;
    st = ir->port.rail_claim(ir->port.ctx);
    if (st != AMUSANT_OK) {
        return learn_fail(ir, st);
    }
    ir->have |= AMUSANT_IR_HAVE_RAIL;
    st = ir->port.rx_open(ir->port.ctx); /* includes the receiver's power-up settle (ESP binding) */
    if (st != AMUSANT_OK) {
        return learn_fail(ir, st);
    }
    ir->have |= AMUSANT_IR_HAVE_RX;
    st = ir->port.rx_arm(ir->port.ctx);
    if (st != AMUSANT_OK) {
        return learn_fail(ir, st);
    }
    ir->deadline_ms = ir->port.now_ms(ir->port.ctx) + timeout_ms;
    ir->state = AMUSANT_IR_RX_LEARN;
    return AMUSANT_PENDING;
}

#if CONFIG_AMUSANT_IR_EXT_RX
/* The external receiver's learn start (amusant_ir.h). It never claims the rail: no rail_claim call, no HAVE_RAIL, no
 * RAIL_5V lease. It keeps the amplifier exclusion. The hardware it opens is the receiver pin only (rx_open_ext). */
amusant_status_t amusant_ir_ext_learn_begin(amusant_ir_t *ir, uint32_t timeout_ms)
{
    if (timeout_ms < AMUSANT_IR_LEARN_TIMEOUT_MIN_MS || timeout_ms > AMUSANT_IR_LEARN_TIMEOUT_MAX_MS) {
        return AMUSANT_INVALID;
    }
    if (!ir->port.rx_open_ext) {
        return AMUSANT_UNSUPPORTED; /* this image has no external receiver port: refused before any admission */
    }
    amusant_status_t st = admit(ir, EXT_LEARN_LEASES);
    if (st != AMUSANT_OK) {
        return st;
    }
    ir->ext = true;
    ir->rejected = 0;
    ir->last_reject = AMUSANT_NEC_OK;
    st = ir->port.audio_excl_begin(ir->port.ctx, &ir->audio_epoch); /* the vendor note for the amplifier stays in force (4.15) */
    if (st != AMUSANT_OK) {
        return learn_fail(ir, st);
    }
    ir->have |= AMUSANT_IR_HAVE_AUDIO;
    st = ir->port.rx_open_ext(ir->port.ctx);
    if (st != AMUSANT_OK) {
        return learn_fail(ir, st);
    }
    ir->have |= AMUSANT_IR_HAVE_RX;
    st = ir->port.rx_arm(ir->port.ctx);
    if (st != AMUSANT_OK) {
        return learn_fail(ir, st);
    }
    ir->deadline_ms = ir->port.now_ms(ir->port.ctx) + timeout_ms;
    ir->state = AMUSANT_IR_RX_LEARN;
    return AMUSANT_PENDING;
}
#endif

static amusant_status_t learn_end(amusant_ir_t *ir, amusant_ir_learn_result_t *out, amusant_status_t st,
                                  const amusant_nec_frame_t *frame)
{
    out->status = st;
    out->rejected = ir->rejected;
    out->last_reject = ir->last_reject;
#if CONFIG_AMUSANT_IR_EXT_RX
    out->ext = ir->ext;
#endif
    if (st == AMUSANT_OK && frame) {
        out->frame = *frame;
        ir->stats.learn_ok++;
    } else {
        ir->stats.learn_failed++;
    }
    cleanup(ir);
    amusant_ir_learn_result_t s = *out;
    memset(&s.frame, 0, sizeof(s.frame)); /* the diagnostic never gets the decoded frame */
#if CONFIG_AMUSANT_IR_LEARN_LONG
    memset(&s.long_frame, 0, sizeof(s.long_frame));
    s.have_long = false;
#endif
    learn_summary(ir, &s);
    return st;
}
#if CONFIG_AMUSANT_IR_LEARN_LONG
static amusant_status_t learn_end_long(amusant_ir_t *ir, amusant_ir_learn_result_t *out,
                                       const amusant_learnlong_frame_t *lf)
{
    out->status = AMUSANT_OK;
    out->rejected = ir->rejected;
    out->last_reject = ir->last_reject;
#if CONFIG_AMUSANT_IR_EXT_RX
    out->ext = ir->ext;
#endif
    out->have_long = true;
    out->long_frame = *lf;
    ir->stats.learn_ok++;
    cleanup(ir);
    amusant_ir_learn_result_t s = *out;
    memset(&s.frame, 0, sizeof(s.frame));
    memset(&s.long_frame, 0, sizeof(s.long_frame));
    s.have_long = false;
    learn_summary(ir, &s);
    return AMUSANT_OK;
}
#endif

#if CONFIG_AMUSANT_IR_RAW_DUMP
void amusant_ir_set_dump_port(amusant_ir_t *ir, const amusant_ir_dump_port_t *port)
{
    ir->dump_port = *port;
}

amusant_status_t amusant_ir_dump_begin(amusant_ir_t *ir, uint32_t duration_ms)
{
    if (duration_ms < AMUSANT_IR_DUMP_MIN_MS || duration_ms > AMUSANT_IR_DUMP_MAX_MS) {
        return AMUSANT_INVALID;
    }
    if (!ir->dump_port.rx_open_dump || !ir->dump_port.dump_stash || !ir->dump_port.dump_emit) {
        return AMUSANT_UNSUPPORTED;
    }
    amusant_status_t st = admit(ir, LEARN_LEASES);
    if (st != AMUSANT_OK) {
        return st;
    }
    ir->dump_captures = ir->dump_dropped = 0;
    st = ir->port.audio_excl_begin(ir->port.ctx, &ir->audio_epoch);
    if (st != AMUSANT_OK) {
        return fail(ir, st);
    }
    ir->have |= AMUSANT_IR_HAVE_AUDIO;
    st = ir->port.rail_claim(ir->port.ctx);
    if (st != AMUSANT_OK) {
        return fail(ir, st);
    }
    ir->have |= AMUSANT_IR_HAVE_RAIL;
    st = ir->dump_port.rx_open_dump(ir->port.ctx);
    if (st != AMUSANT_OK) {
        return fail(ir, st);
    }
    ir->have |= AMUSANT_IR_HAVE_RX;
    st = ir->port.rx_arm(ir->port.ctx);
    if (st != AMUSANT_OK) {
        return fail(ir, st);
    }
    ir->dump_start_ms = ir->port.now_ms(ir->port.ctx);
    ir->deadline_ms = ir->dump_start_ms + duration_ms;
    ir->dump = true;
    ir->state = AMUSANT_IR_RX_LEARN;
    return AMUSANT_PENDING;
}

#if AMUSANT_IR_EXT_DUMP
/* Capture-only raw dump on the external receiver (G10, task 24 go/no-go, design 11.7). No EXT_5V claim or RAIL_5V lease;
 * keeps speaker-amp exclusion (requirement 4.15); reuses dump_poll/dump_end and AMUSANT_IR_DUMP_RX_WORDS (512 symbols). */
amusant_status_t amusant_ir_ext_dump_begin(amusant_ir_t *ir, uint32_t duration_ms)
{
    if (duration_ms < AMUSANT_IR_DUMP_MIN_MS || duration_ms > AMUSANT_IR_DUMP_MAX_MS) {
        return AMUSANT_INVALID;
    }
    if (!ir->dump_port.rx_open_ext_dump || !ir->dump_port.dump_stash || !ir->dump_port.dump_emit) {
        return AMUSANT_UNSUPPORTED;
    }
    amusant_status_t st = admit(ir, EXT_LEARN_LEASES);
    if (st != AMUSANT_OK) {
        return st;
    }
    ir->ext = true;
    ir->dump_captures = ir->dump_dropped = 0;
    st = ir->port.audio_excl_begin(ir->port.ctx, &ir->audio_epoch);
    if (st != AMUSANT_OK) {
        return fail(ir, st);
    }
    ir->have |= AMUSANT_IR_HAVE_AUDIO;
    st = ir->dump_port.rx_open_ext_dump(ir->port.ctx);
    if (st != AMUSANT_OK) {
        return fail(ir, st);
    }
    ir->have |= AMUSANT_IR_HAVE_RX;
    st = ir->port.rx_arm(ir->port.ctx);
    if (st != AMUSANT_OK) {
        return fail(ir, st);
    }
    ir->dump_start_ms = ir->port.now_ms(ir->port.ctx);
    ir->deadline_ms = ir->dump_start_ms + duration_ms;
    ir->dump = true;
    ir->state = AMUSANT_IR_RX_LEARN;
    return AMUSANT_PENDING;
}
#endif

/* Ends a dump: everything is released first, then the result (the reply prints the end line after the release). */
static amusant_status_t dump_end(amusant_ir_t *ir, amusant_ir_learn_result_t *out, amusant_status_t st,
                                 amusant_ir_dump_reason_t reason)
{
    out->status = st;
    out->dump_captures = ir->dump_captures;
    out->dump_dropped = ir->dump_dropped;
    out->dump_reason = reason;
    cleanup(ir);
    return st;
}

static amusant_status_t dump_poll(amusant_ir_t *ir, amusant_ir_learn_result_t *out)
{
    if (ir->cancel) {
        return dump_end(ir, out, AMUSANT_CANCELLED, AMUSANT_IR_DUMP_END_CANCELLED);
    }
    if (ir->port.audio_preempted(ir->port.ctx, ir->audio_epoch)) {
        return dump_end(ir, out, AMUSANT_PREEMPTED, AMUSANT_IR_DUMP_END_PREEMPTED);
    }
    const uint32_t *words = NULL;
    size_t n = 0;
    amusant_status_t st = ir->port.rx_take(ir->port.ctx, &words, &n);
    if (st == AMUSANT_PENDING) {
        if (amusant_time_reached(ir->port.now_ms(ir->port.ctx), ir->deadline_ms)) {
            return dump_end(ir, out, AMUSANT_OK, AMUSANT_IR_DUMP_END_TIME);
        }
        return AMUSANT_PENDING;
    }
    if (st != AMUSANT_OK) {
        return dump_end(ir, out, AMUSANT_IO_ERROR, AMUSANT_IR_DUMP_END_IO_ERROR);
    }
    /* A capture: stash it (the receiver reuses the buffer), re-arm at once, then print the stash. A capture that
     * filled the buffer was cut by the receiver, and a stash that failed lost it: both count as dropped. */
    bool stashed = n > 0 && ir->dump_port.dump_stash(ir->port.ctx, words, n, ir->port.now_ms(ir->port.ctx) - ir->dump_start_ms);
    bool cut = n >= AMUSANT_IR_DUMP_RX_WORDS;
    if ((n > 0 && !stashed) || cut) {
        ir->dump_dropped++;
    }
    uint32_t seq = 0;
    if (stashed) {
        seq = ++ir->dump_captures;
    }
    bool last = ir->dump_captures >= AMUSANT_IR_DUMP_MAX_CAPTURES;
    bool armed = last || ir->port.rx_arm(ir->port.ctx) == AMUSANT_OK;
    if (stashed) {
        ir->dump_port.dump_emit(ir->port.ctx, seq);
    }
    if (!armed) {
        return dump_end(ir, out, AMUSANT_IO_ERROR, AMUSANT_IR_DUMP_END_IO_ERROR);
    }
    if (last) {
        return dump_end(ir, out, AMUSANT_OK, AMUSANT_IR_DUMP_END_MAX);
    }
    return AMUSANT_PENDING;
}
#endif

amusant_status_t amusant_ir_learn_poll(amusant_ir_t *ir, amusant_ir_learn_result_t *out)
{
    amusant_ir_learn_result_t scratch;
    if (!out) {
        out = &scratch;
    }
    memset(out, 0, sizeof(*out));
    if (ir->state != AMUSANT_IR_RX_LEARN) {
        out->status = AMUSANT_INVALID;
        return AMUSANT_INVALID; /* no learn session */
    }
#if CONFIG_AMUSANT_IR_RAW_DUMP
    if (ir->dump) {
        return dump_poll(ir, out);
    }
#endif
    if (ir->cancel) {
        return learn_end(ir, out, AMUSANT_CANCELLED, NULL);
    }
    if (ir->port.audio_preempted(ir->port.ctx, ir->audio_epoch)) {
        return learn_end(ir, out, AMUSANT_PREEMPTED, NULL);
    }
    const uint32_t *words = NULL;
    size_t n = 0;
    amusant_status_t st = ir->port.rx_take(ir->port.ctx, &words, &n);
    if (st == AMUSANT_PENDING) {
        if (amusant_time_reached(ir->port.now_ms(ir->port.ctx), ir->deadline_ms)) {
            return learn_end(ir, out, AMUSANT_TIMEOUT, NULL);
        }
        return AMUSANT_PENDING;
    }
    if (st != AMUSANT_OK) {
        return learn_end(ir, out, AMUSANT_IO_ERROR, NULL);
    }
    amusant_ir_pulse_t pulses[AMUSANT_IR_RX_MAX_WORDS];
    amusant_nec_result_t r = AMUSANT_NEC_OK;
    size_t pairs = amusant_ir_rx_to_pulses(words, n, ir->policy.rx_mark_level, pulses, AMUSANT_IR_RX_MAX_WORDS, &r);
    amusant_nec_frame_t frame;
    if (r == AMUSANT_NEC_OK) {
        r = amusant_nec_decode(pulses, pairs, &frame);
    }
    if (r == AMUSANT_NEC_OK && amusant_nec_frame_valid(&frame)) {
        return learn_end(ir, out, AMUSANT_OK, &frame);
    }
    /* Not a learnable frame (repeat-only, noise, other protocol): keep
     * listening, within the deadline and the capture bound. */
    ir->rejected++;
    ir->stats.rejected_captures++;
    ir->last_reject = r;
    ir->stats.last_reject = r;
    if (ir->port.rx_diag) {
        ir->port.rx_diag(ir->port.ctx, words, n, r);
    }
#if CONFIG_AMUSANT_IR_EXT_RX
    /* A long frame (an A/C-style state frame). */
#if CONFIG_AMUSANT_IR_LEARN_LONG
    if (ir->ext && r == AMUSANT_NEC_BAD_LENGTH && words && n > AMUSANT_NEC_FRAME_PAIRS &&
        (words[0] & 0x7FFFu) >= AMUSANT_IR_EXT_LONG_HEADER_MIN_US) {
        /* Note: amusant_ir_rx_to_pulses caps at AMUSANT_IR_RX_MAX_WORDS (64) and returns pairs=0 for >64-symbol captures,
         * so inspect the raw symbol count and leader mark duration directly before decoding. */
        amusant_learnlong_frame_t lf;
        amusant_learnlong_result_t lr = amusant_learnlong_decode(words, n, ir->policy.rx_mark_level, &lf);
        if (lr == AMUSANT_LEARNLONG_OK) {
            return learn_end_long(ir, out, &lf);
        }
        return learn_end(ir, out,
                         lr == AMUSANT_LEARNLONG_UNSUPPORTED_CARRIER ? AMUSANT_UNSUPPORTED : AMUSANT_INVALID, NULL);
    }
#else
    if (ir->ext && r == AMUSANT_NEC_BAD_LENGTH && pairs > AMUSANT_NEC_FRAME_PAIRS &&
        pulses[0].mark_us >= AMUSANT_IR_EXT_LONG_HEADER_MIN_US) {
        return learn_end(ir, out, AMUSANT_UNSUPPORTED, NULL);
    }
#endif
#endif
    if (ir->rejected >= AMUSANT_IR_LEARN_MAX_CAPTURES) {
        return learn_end(ir, out, AMUSANT_INVALID, NULL);
    }
    if (amusant_time_reached(ir->port.now_ms(ir->port.ctx), ir->deadline_ms)) {
        return learn_end(ir, out, AMUSANT_TIMEOUT, NULL);
    }
    if (ir->port.rx_arm(ir->port.ctx) != AMUSANT_OK) {
        return learn_end(ir, out, AMUSANT_IO_ERROR, NULL);
    }
    return AMUSANT_PENDING;
}

void amusant_ir_cancel(amusant_ir_t *ir)
{
    if (ir->state == AMUSANT_IR_RX_LEARN || ir->state == AMUSANT_IR_ACQUIRING) {
        ir->cancel = true;
    }
}

#if AMUSANT_IR_SENDCAP
/* The send-and-capture step (amusant_ir.h). Admission and hardware order: leases, amplifier exclusion, the external receiver
 * opened and armed (before anything is sent), the rail, the TX channel, the send; then TX close and rail release, then the wait
 * for the capture, the comparison, and the common cleanup (receiver, audio, leases). */
amusant_status_t amusant_ir_sendcap(amusant_ir_t *ir, const amusant_nec_frame_t *frame, bool sampling, amusant_sendcap_result_t *out)
{
    amusant_sendcap_result_t scratch;
    if (!out) {
        out = &scratch;
    }
    memset(out, 0, sizeof(*out));
    out->mismatch = AMUSANT_SENDCAP_NO_CAPTURE;
    if (!ir->port.rx_open_cap || !ir->port.rx_collect) {
        return AMUSANT_UNSUPPORTED; /* before any admission */
    }
    const bool is_long = frame && amusant_frame_is_long_ref(frame);
    uint32_t words[AMUSANT_IR_TX_MAX_WORDS];
    int n = 0;
    if (is_long) {
        if (!ir->port.tx_send_long || !ir->port.tx_long_known || !ir->port.tx_long_known(ir->port.ctx, frame->address)) {
            return AMUSANT_UNSUPPORTED;
        }
    } else {
        if (!frame || !amusant_nec_frame_valid(frame)) {
            return AMUSANT_INVALID;
        }
        n = amusant_nec_build_tx(frame, 0, words, AMUSANT_IR_TX_MAX_WORDS);
        if (n <= 0) {
            return AMUSANT_INVALID;
        }
    }
    amusant_status_t st = admit(ir, SENDCAP_LEASES);
    if (st != AMUSANT_OK) {
        return st;
    }
    st = ir->port.audio_excl_begin(ir->port.ctx, &ir->audio_epoch);
    if (st != AMUSANT_OK) {
        ir->stats.send_failed++;
        return fail(ir, st);
    }
    ir->have |= AMUSANT_IR_HAVE_AUDIO;
    st = ir->port.rx_open_cap(ir->port.ctx); /* the receiver first: it listens before the first mark */
    if (st != AMUSANT_OK) {
        ir->stats.send_failed++;
        return fail(ir, st);
    }
    ir->have |= AMUSANT_IR_HAVE_RX;
    st = ir->port.rx_arm(ir->port.ctx);
    if (st != AMUSANT_OK) {
        ir->stats.send_failed++;
        return fail(ir, st);
    }
    if (ir->port.tx_sampling && !sampling) {
        ir->port.tx_sampling(ir->port.ctx, false);
    }
    st = ir->port.rail_claim(ir->port.ctx);
    if (st != AMUSANT_OK) {
        ir->stats.send_failed++;
        st = fail(ir, st);
        goto sampling_back;
    }
    ir->have |= AMUSANT_IR_HAVE_RAIL;
    st = ir->port.tx_open(ir->port.ctx);
    if (st != AMUSANT_OK) {
        ir->stats.send_failed++;
        st = fail(ir, st);
        goto sampling_back;
    }
    ir->have |= AMUSANT_IR_HAVE_TX;
    ir->state = AMUSANT_IR_TX_SEND;
    st = is_long ? ir->port.tx_send_long(ir->port.ctx, frame->address, AMUSANT_IR_TX_LONG_TIMEOUT_MS)
                 : ir->port.tx_send(ir->port.ctx, words, (size_t)n, AMUSANT_IR_TX_TIMEOUT_MS);
    if (st == AMUSANT_OK) {
        st = AMUSANT_SENT;
        ir->stats.sent++;
    } else {
        st = (st == AMUSANT_TIMEOUT) ? AMUSANT_TIMEOUT : AMUSANT_IO_ERROR;
        ir->stats.send_failed++;
    }
    /* The transmission is over: close it and release the rail now, so that the wait for the capture below keeps the rail on
     * for no longer than a plain send (and the sampler's last gap ends at the release). The common cleanup retries a release
     * that failed. */
    ir->state = AMUSANT_IR_CLEANUP;
    if (ir->have & AMUSANT_IR_HAVE_TX) {
        ir->have &= ~(uint32_t)AMUSANT_IR_HAVE_TX;
        ir->port.tx_close(ir->port.ctx);
    }
    if (ir->have & AMUSANT_IR_HAVE_RAIL) {
        if (ir->port.rail_release(ir->port.ctx) == AMUSANT_OK) {
            ir->have &= ~(uint32_t)AMUSANT_IR_HAVE_RAIL;
        }
    }
    if (st == AMUSANT_SENT) {
        const uint32_t *cw = NULL;
        size_t cn = 0;
        if (ir->port.rx_collect(ir->port.ctx, AMUSANT_IR_SENDCAP_COLLECT_MS, &cw, &cn) != AMUSANT_OK) {
            cw = NULL;
            cn = 0;
        }
        amusant_sendcap_compare(cw, cn, ir->policy.rx_mark_level, frame, out); /* before rx_close: the words die with the channel */
    }
    cleanup(ir);
sampling_back:
    if (ir->port.tx_sampling && !sampling) {
        ir->port.tx_sampling(ir->port.ctx, true);
    }
    return st;
}
#endif

amusant_status_t amusant_ir_send(amusant_ir_t *ir, const amusant_nec_frame_t *frame, unsigned repeats)
{
    uint32_t words[AMUSANT_IR_TX_MAX_WORDS];
    int n = 0;
    const bool is_long = amusant_frame_is_long_ref(frame);
#if CONFIG_AMUSANT_IR_LEARN_LONG
    const bool is_learned_long = amusant_frame_is_long_learned(frame);
    amusant_learnlong_frame_t learned_lf;
    memset(&learned_lf, 0, sizeof(learned_lf));
    if (is_learned_long) {
        uint8_t proto = (uint8_t)(frame->address >> 8);
        uint8_t slot_id = (uint8_t)(frame->address & 0xFFu);
        if (!ir->port.tx_send_long_bytes || !ir->port.long_slot_load ||
            !ir->port.long_slot_load(ir->port.ctx, proto, slot_id, &learned_lf) ||
            learned_lf.len != frame->command) {
            return AMUSANT_UNSUPPORTED;
        }
        if (repeats != 0) {
            return AMUSANT_INVALID;
        }
    } else
#endif
    if (is_long) {
        if (!ir->port.tx_send_long || !ir->port.tx_long_known || !ir->port.tx_long_known(ir->port.ctx, frame->address)) {
            /* No encoder in this image, or a reference that is not in its built-in table (an id from a newer or other
             * firmware): refused before any lease, rail or hardware call. Never INVALID after a claim. */
            return AMUSANT_UNSUPPORTED;
        }
        if (repeats != 0) {
            return AMUSANT_INVALID; /* a built-in long frame is sent once */
        }
    } else {
        if (!frame || !amusant_nec_frame_valid(frame) || repeats > AMUSANT_NEC_MAX_REPEATS) {
            return AMUSANT_INVALID;
        }
        n = amusant_nec_build_tx(frame, repeats, words, AMUSANT_IR_TX_MAX_WORDS);
        if (n <= 0) {
            return AMUSANT_INVALID;
        }
    }
    amusant_status_t st = admit(ir, SEND_LEASES);
    if (st != AMUSANT_OK) {
        return st;
    }
    st = ir->port.rail_claim(ir->port.ctx);
    if (st != AMUSANT_OK) {
        ir->stats.send_failed++;
        return fail(ir, st);
    }
    ir->have |= AMUSANT_IR_HAVE_RAIL;
    st = ir->port.tx_open(ir->port.ctx);
    if (st != AMUSANT_OK) {
        ir->stats.send_failed++;
        return fail(ir, st);
    }
    ir->have |= AMUSANT_IR_HAVE_TX;
    ir->state = AMUSANT_IR_TX_SEND;
#if CONFIG_AMUSANT_IR_LEARN_LONG
    if (is_learned_long) {
        st = ir->port.tx_send_long_bytes(ir->port.ctx, learned_lf.proto, learned_lf.bytes, learned_lf.len,
                                         AMUSANT_IR_TX_LONG_TIMEOUT_MS);
    } else
#endif
    st = is_long ? ir->port.tx_send_long(ir->port.ctx, frame->address, AMUSANT_IR_TX_LONG_TIMEOUT_MS)
                 : ir->port.tx_send(ir->port.ctx, words, (size_t)n, AMUSANT_IR_TX_TIMEOUT_MS);
    if (st == AMUSANT_OK) {
        st = AMUSANT_SENT;
        ir->stats.sent++;
    } else {
        /* Partly on air is possible: report the driver error, never retry. */
        st = (st == AMUSANT_TIMEOUT) ? AMUSANT_TIMEOUT : AMUSANT_IO_ERROR;
        ir->stats.send_failed++;
    }
    cleanup(ir);
    return st;
}

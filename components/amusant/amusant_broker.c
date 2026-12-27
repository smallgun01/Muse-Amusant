/*
 * Amusant v2: action broker (host-testable, no ESP-IDF).
 * Compiled only with CONFIG_AMUSANT_IR (components/amusant/CMakeLists.txt).
 */
#include "amusant_broker.h"

#include <string.h>

#if AMUSANT_IR_SENDCAP
#define IS_SEND_KIND(k) ((k) == AMUSANT_ACT_IR_SEND || (k) == AMUSANT_ACT_IR_SENDCAP) /* both name a record id */
#else
#define IS_SEND_KIND(k) ((k) == AMUSANT_ACT_IR_SEND)
#endif
#if AMUSANT_IR_EXT_DUMP
#define IS_DUMP_KIND(k) ((k) == AMUSANT_ACT_IR_DUMP || (k) == AMUSANT_ACT_IR_DUMP_EXT)
#else
#define IS_DUMP_KIND(k) ((k) == AMUSANT_ACT_IR_DUMP)
#endif

static bool take(amusant_broker_t *b)
{
    return b->lk.lock ? b->lk.lock(b->lk.ctx) : true;
}

static void give(amusant_broker_t *b)
{
    if (b->lk.unlock) {
        b->lk.unlock(b->lk.ctx);
    }
}

static uint32_t now_ms(const amusant_broker_t *b)
{
    return b->ir->port.now_ms(b->ir->port.ctx);
}

void amusant_broker_init(amusant_broker_t *b, amusant_lock_port_t lk, amusant_ir_t *ir, amusant_record_port_t records,
                         amusant_broker_policy_t policy)
{
    memset(b, 0, sizeof(*b));
    b->lk = lk;
    b->ir = ir;
    b->records = records;
    b->policy = policy;
}

bool amusant_record_id_valid(const char *id)
{
    if (!id) {
        return false;
    }
    size_t n = 0;
    for (; id[n]; n++) {
        char c = id[n];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' ||
                  c == '-';
        if (!ok || n >= AMUSANT_RECORD_ID_MAX) {
            return false;
        }
    }
    return n > 0;
}

/* Source policy for each action (design: learning is local physical intent
 * only; Muse needs the local opt-in and the current session; rules are G3). */
static amusant_status_t source_allowed(const amusant_broker_t *b, const amusant_request_t *r)
{
    if (IS_DUMP_KIND(r->kind) && r->source != AMUSANT_SRC_BENCH) {
        return AMUSANT_DENIED; /* the raw dump exists for the wired bench word only */
    }
#if AMUSANT_IR_SENDCAP
    if (r->kind == AMUSANT_ACT_IR_SENDCAP && r->source != AMUSANT_SRC_BENCH) {
        return AMUSANT_DENIED; /* the send-and-capture step exists for the wired bench word only: no menu, no Muse, no rule */
    }
#endif
    switch (r->source) {
    case AMUSANT_SRC_LOCAL_UI:
    case AMUSANT_SRC_BENCH:
        return AMUSANT_OK;
    case AMUSANT_SRC_MUSE:
        if (r->kind != AMUSANT_ACT_IR_SEND || !b->policy.remote_enabled) {
            return AMUSANT_DENIED;
        }
        return r->session_gen == b->session_gen ? AMUSANT_OK : AMUSANT_DENIED;
    case AMUSANT_SRC_LOCAL_RULE:
    default:
        return AMUSANT_DENIED;
    }
}

static bool id_in_use(const amusant_broker_t *b, uint32_t id)
{
    if (b->has_active && b->active.id == id) {
        return true;
    }
    for (uint8_t i = 0; i < b->count; i++) {
        if (b->q[(b->head + i) % AMUSANT_BROKER_QUEUE_CAP].id == id) {
            return true;
        }
    }
    return false;
}

amusant_status_t amusant_broker_submit(amusant_broker_t *b, const amusant_request_t *req)
{
    if (!b || !req || !req->done || (int)req->kind < 0 || req->kind >= AMUSANT_ACT_COUNT_ || (int)req->source < 0 ||
        req->source >= AMUSANT_SRC_COUNT_) {
        if (b) {
            b->stats.rejected++;
        }
        return AMUSANT_INVALID;
    }
    amusant_status_t st = AMUSANT_OK;
    if (!b->ir->policy.enabled) {
        st = AMUSANT_UNSUPPORTED;
#if !CONFIG_AMUSANT_IR_RAW_DUMP
    } else if (req->kind == AMUSANT_ACT_IR_DUMP) {
        st = AMUSANT_UNSUPPORTED;
#else
    } else if (IS_DUMP_KIND(req->kind) &&
               (req->arg.learn.timeout_ms < AMUSANT_IR_DUMP_MIN_MS || req->arg.learn.timeout_ms > AMUSANT_IR_DUMP_MAX_MS)) {
        st = AMUSANT_INVALID;
#endif
    } else if (req->kind == AMUSANT_ACT_IR_LEARN &&
               (req->arg.learn.timeout_ms < AMUSANT_IR_LEARN_TIMEOUT_MIN_MS ||
                req->arg.learn.timeout_ms > AMUSANT_IR_LEARN_TIMEOUT_MAX_MS)) {
        st = AMUSANT_INVALID;
#if CONFIG_AMUSANT_IR_EXT_RX
    } else if (req->kind == AMUSANT_ACT_IR_LEARN_EXT &&
               (req->arg.learn.timeout_ms < AMUSANT_IR_LEARN_TIMEOUT_MIN_MS ||
                req->arg.learn.timeout_ms > AMUSANT_IR_LEARN_TIMEOUT_MAX_MS)) {
        st = AMUSANT_INVALID;
#endif
    } else if (IS_SEND_KIND(req->kind) &&
               (memchr(req->arg.send.record_id, '\0', sizeof(req->arg.send.record_id)) == NULL ||
                !amusant_record_id_valid(req->arg.send.record_id) || req->arg.send.repeats > AMUSANT_NEC_MAX_REPEATS)) {
        st = AMUSANT_INVALID;
    } else {
        st = source_allowed(b, req);
    }
    if (st == AMUSANT_OK) {
        uint32_t now = now_ms(b);
        if (amusant_time_reached(now, req->expires_ms)) {
            st = AMUSANT_TIMEOUT;
        } else if (req->expires_ms - now > AMUSANT_REQUEST_MAX_WINDOW_MS) {
            st = AMUSANT_INVALID;
        }
    }
    if (st != AMUSANT_OK) {
        b->stats.rejected++;
        return st;
    }
    if (!take(b)) {
        b->stats.rejected++;
        return AMUSANT_BUSY;
    }
    if (b->count >= AMUSANT_BROKER_QUEUE_CAP || id_in_use(b, req->id)) {
        st = AMUSANT_BUSY;
    } else {
        uint8_t slot = (uint8_t)((b->head + b->count) % AMUSANT_BROKER_QUEUE_CAP);
        b->q[slot] = *req;
        b->q_cancelled[slot] = false;
        b->count++;
        b->stats.accepted++;
        st = AMUSANT_PENDING;
    }
    give(b);
    if (st != AMUSANT_PENDING) {
        b->stats.rejected++;
    }
    return st;
}

static void reply(amusant_broker_t *b, const amusant_request_t *r, amusant_status_t st,
                  const amusant_ir_learn_result_t *learn)
{
    amusant_reply_t rep;
    memset(&rep, 0, sizeof(rep));
    rep.request_id = r->id;
    rep.kind = r->kind;
    rep.source = r->source;
    rep.status = st;
    rep.appliance_state_known = false;
    if (learn) {
        rep.rejected = learn->rejected;
        rep.last_reject = learn->last_reject;
        if (st == AMUSANT_OK) {
            rep.frame = learn->frame;
#if CONFIG_AMUSANT_IR_LEARN_LONG
            if (learn->have_long) {
                rep.have_long = true;
                rep.long_frame = learn->long_frame;
            }
#endif
        }
        rep.dump_captures = learn->dump_captures;
        rep.dump_dropped = learn->dump_dropped;
        rep.dump_reason = learn->dump_reason;
    }
    b->stats.completed++;
    r->done(r->done_ctx, &rep);
}

static void run_send(amusant_broker_t *b, const amusant_request_t *r)
{
    uint32_t now = now_ms(b);
    if (b->tx_seen && (uint32_t)(now - b->last_tx_ms) < AMUSANT_IR_MIN_INTERVAL_MS) {
        b->stats.rate_limited++;
        reply(b, r, AMUSANT_BUSY, NULL);
        return;
    }
    amusant_nec_frame_t frame;
    memset(&frame, 0, sizeof(frame));
    amusant_status_t st = AMUSANT_NOT_FOUND;
    if (b->records.resolve) {
        st = b->records.resolve(b->records.ctx, r->arg.send.record_id, r->source, &frame);
    }
    if (st == AMUSANT_OK && !amusant_frame_holdable(&frame)) {
        st = AMUSANT_INVALID; /* a damaged record never reaches the driver */
    }
    if (st != AMUSANT_OK) {
        reply(b, r, st, NULL);
        return;
    }
    st = amusant_ir_send(b->ir, &frame, r->arg.send.repeats);
    if (st == AMUSANT_SENT || st == AMUSANT_TIMEOUT || st == AMUSANT_IO_ERROR) {
        b->tx_seen = true; /* something may have been on air: rate-limit from here */
        b->last_tx_ms = now_ms(b);
    }
    reply(b, r, st, NULL);
}

#if AMUSANT_IR_SENDCAP
/* The send-and-capture request (wired bench only, checked at admission): the same rate limit and record resolution as a send,
 * then one IR transaction in two phases (amusant_ir_sendcap). The reply carries the comparison. */
static void run_sendcap(amusant_broker_t *b, const amusant_request_t *r)
{
    amusant_reply_t rep;
    memset(&rep, 0, sizeof(rep));
    rep.request_id = r->id;
    rep.kind = r->kind;
    rep.source = r->source;
    rep.appliance_state_known = false;
    uint32_t now = now_ms(b);
    amusant_nec_frame_t frame;
    memset(&frame, 0, sizeof(frame));
    amusant_status_t st;
    if (b->tx_seen && (uint32_t)(now - b->last_tx_ms) < AMUSANT_IR_MIN_INTERVAL_MS) {
        b->stats.rate_limited++;
        st = AMUSANT_BUSY;
    } else {
        st = AMUSANT_NOT_FOUND;
        if (b->records.resolve) {
            st = b->records.resolve(b->records.ctx, r->arg.send.record_id, r->source, &frame);
        }
        if (st == AMUSANT_OK && !amusant_frame_holdable(&frame)) {
            st = AMUSANT_INVALID;
        }
        if (st == AMUSANT_OK) {
            st = amusant_ir_sendcap(b->ir, &frame, !r->arg.send.no_sample, &rep.sendcap);
            if (st == AMUSANT_SENT || st == AMUSANT_TIMEOUT || st == AMUSANT_IO_ERROR) {
                b->tx_seen = true;
                b->last_tx_ms = now_ms(b);
            }
        }
    }
    rep.status = st;
    b->stats.completed++;
    r->done(r->done_ctx, &rep);
}
#endif

/* A release the IR service could not finish (rail switch-off failed, lease lock timed out) is retried by the
 * worker: at most AMUSANT_BROKER_RELEASE_RETRIES times, AMUSANT_BROKER_RELEASE_RETRY_MS apart, while the broker is
 * otherwise idle. After that the release stays pending and the next learn or send retries it first (admit). */
static bool release_retry_wanted(const amusant_broker_t *b)
{
    return amusant_ir_release_pending(b->ir) && b->release_retries < AMUSANT_BROKER_RELEASE_RETRIES;
}

static bool release_retry(amusant_broker_t *b, uint32_t *wait_ms)
{
    if (!amusant_ir_release_pending(b->ir)) {
        b->release_retries = 0;
        return false;
    }
    if (b->release_retries >= AMUSANT_BROKER_RELEASE_RETRIES) {
        return false;
    }
    b->release_retries++;
    if (amusant_ir_retry_release(b->ir) == AMUSANT_OK) {
        b->release_retries = 0;
        return false;
    }
    *wait_ms = AMUSANT_BROKER_RELEASE_RETRY_MS;
    return release_retry_wanted(b);
}

/* End of a step that did work: more work if a request is queued or running, or a release retry is due. */
static bool step_more(amusant_broker_t *b, uint32_t *wait_ms)
{
    if (b->count > 0 || b->has_active) {
        return true;
    }
    if (!amusant_ir_release_pending(b->ir)) {
        b->release_retries = 0; /* a release finished (here or by the next admit): the budget starts over */
    }
    if (release_retry_wanted(b)) {
        *wait_ms = AMUSANT_BROKER_RELEASE_RETRY_MS;
        return true;
    }
    return false;
}

bool amusant_broker_step(amusant_broker_t *b, uint32_t *wait_ms)
{
    uint32_t scratch;
    if (!wait_ms) {
        wait_ms = &scratch;
    }
    *wait_ms = 0;
    if (b->has_active) {
        if (!b->fin_pending) {
            amusant_ir_learn_result_t res;
            amusant_status_t st = amusant_ir_learn_poll(b->ir, &res);
            if (st == AMUSANT_PENDING) {
                *wait_ms = AMUSANT_BROKER_POLL_MS;
                return true;
            }
            b->fin_st = st; /* the learn is over and released; only the active slot is still to be cleared */
            b->fin_res = res;
            b->fin_pending = true;
        }
        /* Only the worker writes the active slot, and always under the lock, which orders it against
         * amusant_broker_cancel() readers. If the lock cannot be taken the finished result is kept
         * (fin_*) and the clear is retried at the next step: never an unlocked write. */
        if (!take(b)) {
            *wait_ms = AMUSANT_BROKER_POLL_MS;
            return true;
        }
        b->has_active = false;
        give(b);
        b->fin_pending = false;
        amusant_request_t done = b->active;
        amusant_status_t st = b->fin_st;
        if (st == AMUSANT_CANCELLED) {
            b->stats.cancelled++;
        }
        reply(b, &done, st, &b->fin_res);
        return step_more(b, wait_ms);
    }
    if (!take(b)) {
        *wait_ms = AMUSANT_BROKER_POLL_MS;
        return true;
    }
    if (b->count == 0) {
        give(b);
        return release_retry(b, wait_ms);
    }
    uint8_t slot = b->head;
    amusant_request_t r = b->q[slot];
    bool cancelled = b->q_cancelled[slot];
    b->head = (uint8_t)((b->head + 1) % AMUSANT_BROKER_QUEUE_CAP);
    b->count--;
    uint32_t gen = b->session_gen;
    bool remote = b->policy.remote_enabled;
    give(b);

    if (cancelled) {
        b->stats.cancelled++;
        reply(b, &r, AMUSANT_CANCELLED, NULL);
    } else if (amusant_time_reached(now_ms(b), r.expires_ms)) {
        b->stats.expired++;
        reply(b, &r, AMUSANT_TIMEOUT, NULL);
    } else if (r.source == AMUSANT_SRC_MUSE && (r.session_gen != gen || !remote)) {
        b->stats.stale++;
        reply(b, &r, AMUSANT_DENIED, NULL); /* stale session or opt-in turned off: never executed */
#if CONFIG_AMUSANT_IR_EXT_RX
    } else if (r.kind == AMUSANT_ACT_IR_LEARN_EXT) {
        amusant_status_t st = amusant_ir_ext_learn_begin(b->ir, r.arg.learn.timeout_ms);
        if (st == AMUSANT_PENDING) {
            bool locked = take(b);
            b->active = r;
            b->has_active = true;
            if (locked) {
                give(b);
            }
            *wait_ms = AMUSANT_BROKER_POLL_MS;
            return true;
        }
        reply(b, &r, st, NULL);
#endif
#if AMUSANT_IR_SENDCAP
    } else if (r.kind == AMUSANT_ACT_IR_SENDCAP) {
        run_sendcap(b, &r);
#endif
    } else if (r.kind == AMUSANT_ACT_IR_LEARN || IS_DUMP_KIND(r.kind)) {
        amusant_status_t st;
#if AMUSANT_IR_EXT_DUMP
        st = r.kind == AMUSANT_ACT_IR_DUMP_EXT ? amusant_ir_ext_dump_begin(b->ir, r.arg.learn.timeout_ms)
             : r.kind == AMUSANT_ACT_IR_DUMP   ? amusant_ir_dump_begin(b->ir, r.arg.learn.timeout_ms)
                                               : amusant_ir_learn_begin(b->ir, r.arg.learn.timeout_ms);
#elif CONFIG_AMUSANT_IR_RAW_DUMP
        st = r.kind == AMUSANT_ACT_IR_DUMP ? amusant_ir_dump_begin(b->ir, r.arg.learn.timeout_ms)
                                           : amusant_ir_learn_begin(b->ir, r.arg.learn.timeout_ms);
#else
        st = amusant_ir_learn_begin(b->ir, r.arg.learn.timeout_ms);
#endif
        if (st == AMUSANT_PENDING) {
            bool locked = take(b);
            b->active = r;
            b->has_active = true;
            if (locked) {
                give(b);
            }
            *wait_ms = AMUSANT_BROKER_POLL_MS;
            return true;
        }
        reply(b, &r, st, NULL);
    } else {
        run_send(b, &r);
    }
    return step_more(b, wait_ms);
}

amusant_status_t amusant_broker_cancel(amusant_broker_t *b, uint32_t request_id)
{
    if (!take(b)) {
        return AMUSANT_BUSY;
    }
    amusant_status_t st = AMUSANT_NOT_FOUND;
    if (b->has_active && b->active.id == request_id) {
        amusant_ir_cancel(b->ir);
        st = AMUSANT_OK;
    } else {
        for (uint8_t i = 0; i < b->count; i++) {
            uint8_t slot = (uint8_t)((b->head + i) % AMUSANT_BROKER_QUEUE_CAP);
            if (b->q[slot].id == request_id) {
                b->q_cancelled[slot] = true;
                st = AMUSANT_OK;
                break;
            }
        }
    }
    give(b);
    return st;
}

void amusant_broker_session_changed(amusant_broker_t *b, uint32_t session_gen)
{
    if (take(b)) {
        b->session_gen = session_gen;
        give(b);
    }
}

void amusant_broker_set_remote(amusant_broker_t *b, bool enabled)
{
    if (take(b)) {
        b->policy.remote_enabled = enabled;
        give(b);
    }
}

bool amusant_broker_busy(amusant_broker_t *b)
{
    if (!take(b)) {
        return true;
    }
    bool busy = b->count > 0 || b->has_active || release_retry_wanted(b);
    give(b);
    return busy;
}

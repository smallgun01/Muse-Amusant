/*
 * Amusant v2 (Jellii Unleashed): action broker (G1 task 4, IR actions only).
 *
 * One typed entry point for local UI, bench and (from task 6) Muse requests.
 * Admission order (design "Action broker / policy / leases"): feature ->
 * schema and size -> source and session -> source policy -> deadline and
 * rate -> resource lease (inside the IR service) -> execute -> release ->
 * exactly one terminal reply.
 *
 * amusant_broker_submit() never blocks on hardware: it validates, copies the
 * request into a bounded queue (AMUSANT_BROKER_QUEUE_CAP) and returns
 * AMUSANT_PENDING, after which exactly one reply follows; any other return
 * value is an immediate rejection and no reply follows. A single worker
 * calls amusant_broker_step(); the ESP binding runs it in an on-demand task
 * that exits when idle (amusant_ir_esp.c).
 *
 * Not in this task (docs/v2/ir-service.md section 10): the completed-request
 * deduplication cache and the Muse opt-in/allow-list (task 6), rules (G3).
 *
 * Plain C, no ESP-IDF dependency.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "amusant_ir.h"
#include "amusant_lease.h"
#include "amusant_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AMUSANT_BROKER_QUEUE_CAP 8u
#define AMUSANT_RECORD_ID_MAX 24u          /* ASCII [A-Za-z0-9._-] */
#define AMUSANT_IR_MIN_INTERVAL_MS 1000u   /* at most one IR transmission per second */
#define AMUSANT_REQUEST_MAX_WINDOW_MS 60000u
#define AMUSANT_BROKER_POLL_MS 20u         /* worker poll interval while a learn runs */
#define AMUSANT_BROKER_RELEASE_RETRY_MS 500u /* back-off between retries of a release the IR service left pending */
#define AMUSANT_BROKER_RELEASE_RETRIES 5u    /* retries while idle; then the next learn or send retries first */

typedef enum {
    AMUSANT_SRC_LOCAL_UI = 0,
    AMUSANT_SRC_LOCAL_RULE,
    AMUSANT_SRC_MUSE,
    AMUSANT_SRC_BENCH, /* wired developer console only */
    AMUSANT_SRC_COUNT_
} amusant_source_t;

typedef enum {
    AMUSANT_ACT_IR_LEARN = 0, /* local physical flows only */
    AMUSANT_ACT_IR_SEND,
    AMUSANT_ACT_IR_DUMP, /* raw timing dump (CONFIG_AMUSANT_IR_RAW_DUMP): wired bench source only; timeout_ms is the duration */
#if CONFIG_AMUSANT_IR_EXT_RX
    AMUSANT_ACT_IR_LEARN_EXT, /* learn from the external receiver (CONFIG_AMUSANT_IR_EXT_RX): local UI and wired bench only, like LEARN */
#endif
#if AMUSANT_IR_EXT_DUMP
    AMUSANT_ACT_IR_DUMP_EXT, /* capture-only raw dump on the external receiver (G10): wired bench source only, no rail */
#endif
#if AMUSANT_IR_SENDCAP
    AMUSANT_ACT_IR_SENDCAP, /* send and capture on the external receiver (both Grove gates): wired bench source only, never Muse */
#endif
    AMUSANT_ACT_COUNT_
} amusant_action_t;

typedef struct {
    uint32_t request_id;
    amusant_action_t kind;
    amusant_source_t source;
    amusant_status_t status;
    /* AMUSANT_ACT_IR_LEARN with AMUSANT_OK: the validated frame, for a local
     * preview and confirmation; it is never persisted by the broker. */
    amusant_nec_frame_t frame;
    uint16_t rejected;
    amusant_nec_result_t last_reject;
    /* AMUSANT_ACT_IR_DUMP: the session's counts and why it ended (amusant_ir_dump.h) */
    uint16_t dump_captures, dump_dropped;
    amusant_ir_dump_reason_t dump_reason;
    /* AMUSANT_ACT_IR_SEND: always false. AMUSANT_SENT is the driver result. */
    bool appliance_state_known;
#if AMUSANT_IR_SENDCAP
    /* AMUSANT_ACT_IR_SENDCAP with AMUSANT_SENT: the comparison of the capture with the frame sent (amusant_ir_sendcap.h) */
    amusant_sendcap_result_t sendcap;
#endif
#if CONFIG_AMUSANT_IR_LEARN_LONG
    bool have_long;
    amusant_learnlong_frame_t long_frame;
#endif
} amusant_reply_t;

typedef void (*amusant_reply_fn)(void *ctx, const amusant_reply_t *reply);

typedef struct {
    uint32_t id;           /* caller-chosen; unique among queued and active requests */
    amusant_source_t source;
    amusant_action_t kind;
    uint32_t session_gen;  /* AMUSANT_SRC_MUSE only: Link session generation */
    uint32_t expires_ms;   /* monotonic ms; not started after this */
    union {
        struct {
            uint32_t timeout_ms;
        } learn;
        struct {
            char record_id[AMUSANT_RECORD_ID_MAX + 1];
            uint8_t repeats;
#if AMUSANT_IR_SENDCAP
            bool no_sample; /* AMUSANT_ACT_IR_SENDCAP: turn the vout5 sampler off for this transaction (design 8.10) */
#endif
        } send;
    } arg;
    amusant_reply_fn done; /* required; called once, on the worker, without broker locks */
    void *done_ctx;
} amusant_request_t;

/* Resolves an opaque record ID to a validated frame for a source. Returns
 * AMUSANT_OK, AMUSANT_NOT_FOUND, AMUSANT_DENIED (not approved for that
 * source) or AMUSANT_INVALID (damaged record). Task 5 backs it with the
 * store; the bench resolves only its in-RAM last learned frame. */
typedef struct {
    amusant_status_t (*resolve)(void *ctx, const char *record_id, amusant_source_t source, amusant_nec_frame_t *out);
    void *ctx;
} amusant_record_port_t;

typedef struct {
    bool remote_enabled; /* local opt-in for Muse requests; default false (amusant_broker_set_remote) */
} amusant_broker_policy_t;

typedef struct {
    uint32_t accepted, rejected, completed, expired, stale, rate_limited, cancelled;
} amusant_broker_stats_t;

typedef struct {
    amusant_lock_port_t lk;
    amusant_ir_t *ir;
    amusant_record_port_t records;
    amusant_broker_policy_t policy;
    amusant_request_t q[AMUSANT_BROKER_QUEUE_CAP];
    bool q_cancelled[AMUSANT_BROKER_QUEUE_CAP];
    uint8_t head;
    uint8_t count;
    bool has_active;
    amusant_request_t active; /* the running learn */
    bool fin_pending;         /* the learn finished; its active slot is not cleared yet (lock timeout), worker only */
    amusant_status_t fin_st;
    amusant_ir_learn_result_t fin_res;
    uint8_t release_retries;  /* idle retries of a pending release (worker only) */
    uint32_t session_gen;
    bool tx_seen;
    uint32_t last_tx_ms;
    amusant_broker_stats_t stats;
} amusant_broker_t;

void amusant_broker_init(amusant_broker_t *b, amusant_lock_port_t lk, amusant_ir_t *ir, amusant_record_port_t records,
                         amusant_broker_policy_t policy);

/* AMUSANT_PENDING: queued, one reply follows. Anything else: rejected now, no reply. */
amusant_status_t amusant_broker_submit(amusant_broker_t *b, const amusant_request_t *req);

/* Runs one unit of work on the worker. Returns true while work remains (a
 * queued request or a running learn); *wait_ms is how long the worker may
 * sleep before the next step (0: run again now). */
bool amusant_broker_step(amusant_broker_t *b, uint32_t *wait_ms);

/* Cancels a queued request (reply AMUSANT_CANCELLED on the next step) or the
 * running learn. AMUSANT_NOT_FOUND if the ID is neither. */
amusant_status_t amusant_broker_cancel(amusant_broker_t *b, uint32_t request_id);

/* A new Link session: queued Muse requests of older generations are dropped
 * with AMUSANT_DENIED when they reach the front (never executed). */
void amusant_broker_session_changed(amusant_broker_t *b, uint32_t session_gen);

/* The local Muse opt-in (task 6; RAM only, off at every boot). Turning it off
 * drops queued Muse requests with AMUSANT_DENIED when they reach the front. */
void amusant_broker_set_remote(amusant_broker_t *b, bool enabled);

/* True while a request is queued or a learn runs (the worker's exit check).
 * True as well if the lock cannot be taken, so the worker stays. */
bool amusant_broker_busy(amusant_broker_t *b);

/* Validation helper (exposed for tests). */
bool amusant_record_id_valid(const char *id);

#ifdef __cplusplus
}
#endif

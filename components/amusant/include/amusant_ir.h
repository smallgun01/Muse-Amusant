/*
 * Amusant v2 (Jellii Unleashed): IR NEC service state machine (G1 task 4).
 *
 * One service instance owns the IR transaction: learn (receive and validate
 * one NEC frame) or send (transmit one validated frame). It is driven by a
 * single worker (the broker's, amusant_broker.h) and never blocks without a
 * finite timeout. Hardware is reached only through amusant_ir_port_t, which
 * the ESP binding (amusant_ir_esp.c) implements with the board seam
 * (amusant_board.h) and the RMT driver, and host tests implement with fakes.
 *
 * States (docs/v2/ir-service.md section 4):
 *   OFF -> ACQUIRING -> RX_LEARN -> CLEANUP -> OFF   (learn)
 *   OFF -> ACQUIRING -> TX_SEND  -> CLEANUP -> OFF   (send)
 * Any failure, cancel, timeout or preemption goes to CLEANUP, which undoes
 * exactly what was acquired, in reverse order, once.
 *
 * Plain C, no ESP-IDF dependency.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "amusant_ir_dump.h"
#include "amusant_lease.h"
#include "amusant_nec.h"
#include "amusant_types.h"
#if CONFIG_AMUSANT_IR_LEARN_LONG
#include "amusant_ir_learn_long.h"
#endif
#if CONFIG_AMUSANT_IR_RAW_DUMP && CONFIG_AMUSANT_IR_EXT_RX
#define AMUSANT_IR_EXT_DUMP 1 /* capture-only raw dump on G10 (task 24 go/no-go, design 11.7): no rail, no store, no send */
#else
#define AMUSANT_IR_EXT_DUMP 0
#endif
#if CONFIG_AMUSANT_IR_EXT_TX && CONFIG_AMUSANT_IR_EXT_RX
#define AMUSANT_IR_SENDCAP 1 /* the send-and-capture bench step exists only with both Grove gates on (design 8.10, 8.11) */
#include "amusant_ir_sendcap.h"
#else
#define AMUSANT_IR_SENDCAP 0
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define AMUSANT_IR_LEARN_TIMEOUT_MIN_MS 1000u
#define AMUSANT_IR_LEARN_TIMEOUT_MAX_MS 10000u /* requirement 4.1: 10 s target */
#define AMUSANT_IR_LEARN_MAX_CAPTURES 16u      /* rejected captures before the learn fails */
#define AMUSANT_IR_TX_TIMEOUT_MS 1000u         /* frame + 3 repeats is 432 ms on air */
#define AMUSANT_IR_TX_LONG_TIMEOUT_MS 1500u    /* one built-in long frame: about 440 ms of marks and spaces + 100 ms gap = 540 ms on air */

struct amusant_ir_learn_result; /* amusant_ir_learn_result_t, below */

typedef struct {
    /* Board seam: EXT_5V rail (powers IR TX and RX) and speaker-amp exclusion. */
    amusant_status_t (*rail_claim)(void *ctx);
    /* AMUSANT_OK only once the rail is confirmed off (or was not claimed). Any other value: the claim is kept
     * by the board and the service keeps the transaction's HAVE_RAIL (and RAIL_5V lease) for a retry. */
    amusant_status_t (*rail_release)(void *ctx);
    amusant_status_t (*audio_excl_begin)(void *ctx, uint32_t *epoch);
    void (*audio_excl_end)(void *ctx);
    bool (*audio_preempted)(void *ctx, uint32_t epoch);
    /* RMT. rx_take returns AMUSANT_PENDING until one capture finished, then
     * AMUSANT_OK with words valid until the next rx_arm or rx_close. */
    amusant_status_t (*rx_open)(void *ctx);
    amusant_status_t (*rx_arm)(void *ctx);
    amusant_status_t (*rx_take)(void *ctx, const uint32_t **words, size_t *n);
    void (*rx_close)(void *ctx);
    amusant_status_t (*tx_open)(void *ctx);
    amusant_status_t (*tx_send)(void *ctx, const uint32_t *words, size_t n, uint32_t timeout_ms);
    void (*tx_close)(void *ctx);
    uint32_t (*now_ms)(void *ctx);
    void *ctx;
    /* Optional (NULL = none), wired bench diagnostic only: called for every rejected capture with the raw
     * RMT words (levels and durations; the service never passes a decoded address or command). */
    void (*rx_diag)(void *ctx, const uint32_t *words, size_t n, amusant_nec_result_t reason);
    /* Optional (NULL = none), wired bench diagnostic only: called exactly once per learn that got past the
     * no-hardware gates, whatever its source (bench, Tools UI) and outcome (frame, timeout, cancel, preempt,
     * too many rejects, I/O error, or a failed start), after everything was released. Never sees the frame. */
    void (*rx_summary)(void *ctx, const struct amusant_ir_learn_result *res);
    /* Optional (NULL = this image has no built-in long frames; a send of one answers UNSUPPORTED before any hardware
     * call). Sends the built-in frame named by `ref` (an amusant_frame_make_long_ref address: protocol << 8 | id) on the
     * channel tx_open opened, with that frame's own carrier, and returns when the transmission is done or the timeout
     * passed. AMUSANT_INVALID: no such built-in frame (not reached through amusant_ir_send, which checks tx_long_known
 * first). The caller never supplies waveform or bytes. */
    amusant_status_t (*tx_send_long)(void *ctx, uint16_t ref, uint32_t timeout_ms);
    /* Set together with tx_send_long (NULL with it). Pure table lookup, no hardware: true when `ref` names a frame of
     * this image's built-in table. amusant_ir_send asks it before any lease or rail claim; an unknown reference (a
     * newer or other firmware's id) or a NULL hook answers UNSUPPORTED (docs/v2/ir-tx-presets.md, lifecycle). */
    bool (*tx_long_known)(void *ctx, uint16_t ref);
#if CONFIG_AMUSANT_IR_EXT_RX
    /* CONFIG_AMUSANT_IR_EXT_RX only (NULL = no external receiver: amusant_ir_ext_learn_begin answers UNSUPPORTED before any
     * hardware call). Opens the receive channel on the external receiver's pin (amusant_ir_ext_rx.h) with the same buffer and
     * capture settings as rx_open, without any rail or settle. rx_arm, rx_take and rx_close are the ones of the built-in
     * receiver: rx_close closes whichever receiver is open. A failed open releases the pin itself (no rx_close follows). */
    amusant_status_t (*rx_open_ext)(void *ctx);
#endif
#if CONFIG_AMUSANT_IR_LEARN_LONG
    /* Task 24: shared encoder path for a stored learned long frame, and RAM-only slot loader called before any lease/rail claim. */
    amusant_status_t (*tx_send_long_bytes)(void *ctx, uint8_t proto, const uint8_t *bytes, size_t len, uint32_t timeout_ms);
    bool (*long_slot_load)(void *ctx, uint8_t proto, uint8_t slot_id, amusant_learnlong_frame_t *out);
#endif
#if AMUSANT_IR_SENDCAP
    /* Send-and-capture bench step (both Grove gates on; NULL = unsupported before any admission). rx_open_cap is rx_open_ext with a
     * receive buffer of AMUSANT_IR_SENDCAP_RX_WORDS symbols (a failed open releases the pin itself); rx_arm and rx_close are the
     * shared ones. rx_collect waits at most timeout_ms for the armed capture to end: AMUSANT_OK with the words (valid until
     * rx_close), AMUSANT_TIMEOUT when nothing was captured. tx_sampling (optional) turns the send-time sampler on or off for
     * the transaction; the service turns it back on before it returns. */
    amusant_status_t (*rx_open_cap)(void *ctx);
    amusant_status_t (*rx_collect)(void *ctx, uint32_t timeout_ms, const uint32_t **words, size_t *n);
    void (*tx_sampling)(void *ctx, bool on);
#endif
} amusant_ir_port_t;

/* The raw dump's extra hardware seam (CONFIG_AMUSANT_IR_RAW_DUMP, amusant_ir_dump.h), set with amusant_ir_set_dump_port;
 * all three are required, none set = the dump is unsupported. It shares the ctx of amusant_ir_port_t.
 * rx_open_dump is rx_open with a receive buffer of AMUSANT_IR_DUMP_RX_WORDS symbols (rx_take then reports up to that
 * many) and room for one stashed capture. dump_stash copies one capture (false: it could not, the capture is counted as
 * dropped); dump_emit prints the stashed capture (called after the receiver was re-armed, so printing does not stop the
 * capture). */
typedef struct {
    amusant_status_t (*rx_open_dump)(void *ctx);
#if AMUSANT_IR_EXT_DUMP
    /* Opens the external receiver on G10 with AMUSANT_IR_DUMP_RX_WORDS symbols and stash buffers; no rail, no settle. */
    amusant_status_t (*rx_open_ext_dump)(void *ctx);
#endif
    bool (*dump_stash)(void *ctx, const uint32_t *words, size_t n, uint32_t t_ms);
    void (*dump_emit)(void *ctx, uint32_t seq);
} amusant_ir_dump_port_t;

typedef struct {
    bool enabled;      /* feature compiled in and locally enabled */
    bool rail_allowed; /* CONFIG_AMUSANT_IR_RAIL_ALLOWED: owner confirmed a bare-device bench */
    bool rx_mark_level;/* receiver output level during a mark (StickS3: 0, active low) */
} amusant_ir_policy_t;

typedef enum {
    AMUSANT_IR_OFF = 0,
    AMUSANT_IR_ACQUIRING,
    AMUSANT_IR_RX_LEARN,
    AMUSANT_IR_TX_SEND,
    AMUSANT_IR_CLEANUP,
} amusant_ir_state_t;

/* What cleanup has to undo. */
enum {
    AMUSANT_IR_HAVE_LEASES = 1u << 0,
    AMUSANT_IR_HAVE_AUDIO = 1u << 1,
    AMUSANT_IR_HAVE_RAIL = 1u << 2,
    AMUSANT_IR_HAVE_RX = 1u << 3,
    AMUSANT_IR_HAVE_TX = 1u << 4,
};

typedef struct {
    uint32_t learn_ok, learn_failed, sent, send_failed, rejected_captures;
    amusant_nec_result_t last_reject; /* reason of the most recent rejected capture (OK = none yet) */
} amusant_ir_stats_t;

typedef struct amusant_ir_learn_result {
    amusant_status_t status;          /* OK, TIMEOUT, CANCELLED, PREEMPTED, INVALID, IO_ERROR */
    amusant_nec_frame_t frame;        /* valid only with AMUSANT_OK */
    uint16_t rejected;                /* captures rejected during this learn */
    amusant_nec_result_t last_reject; /* reason of the last rejected capture */
    /* Raw dump (amusant_ir_dump_begin) only: status is OK for an ended dump (time or max), else the failure. */
    uint16_t dump_captures, dump_dropped;
    amusant_ir_dump_reason_t dump_reason;
#if CONFIG_AMUSANT_IR_EXT_RX
    bool ext; /* the learn used the external receiver (amusant_ir_ext_learn_begin); false: the built-in receiver */
#endif
#if CONFIG_AMUSANT_IR_LEARN_LONG
    bool have_long;                        /* true when status == AMUSANT_OK and a long frame was learned */
    amusant_learnlong_frame_t long_frame;  /* validated decoded bytes; never passed to rx_summary */
#endif
} amusant_ir_learn_result_t;

typedef struct {
    amusant_ir_port_t port;
    amusant_lease_mgr_t *leases;
    amusant_ir_policy_t policy;
    volatile amusant_ir_state_t state;
    uint32_t have;        /* AMUSANT_IR_HAVE_* */
    uint32_t lease_mask;  /* leases reserved for the current transaction */
    uint32_t audio_epoch;
    uint32_t deadline_ms;
    volatile bool cancel;
    uint16_t rejected;
    amusant_nec_result_t last_reject;
    amusant_ir_stats_t stats;
    amusant_ir_dump_port_t dump_port; /* all NULL until amusant_ir_set_dump_port */
    bool dump;                    /* the running RX_LEARN session is a raw dump */
    uint32_t dump_start_ms;
    uint16_t dump_captures, dump_dropped;
#if CONFIG_AMUSANT_IR_EXT_RX
    bool ext;                     /* the running RX_LEARN session listens on the external receiver */
#endif
} amusant_ir_t;

void amusant_ir_init(amusant_ir_t *ir, const amusant_ir_port_t *port, amusant_lease_mgr_t *leases,
                     amusant_ir_policy_t policy);

/*
 * Starts a bounded learn session: reserves IR_RX + RAIL_5V + AUDIO_EXCL,
 * turns the speaker amp off (refused while audio plays), claims EXT_5V,
 * opens the RX channel and arms one capture. Returns AMUSANT_PENDING (now in
 * RX_LEARN; call amusant_ir_learn_poll) or a terminal error after cleanup.
 * Disabled, rail not allowed, or a bad timeout: refused before any port call.
 */
amusant_status_t amusant_ir_learn_begin(amusant_ir_t *ir, uint32_t timeout_ms);

#if CONFIG_AMUSANT_IR_EXT_RX
/* A capture of more than AMUSANT_NEC_FRAME_PAIRS pairs whose first mark is at least this long (a header, not a glitch) is a long
 * frame (an A/C-style state frame). */
#define AMUSANT_IR_EXT_LONG_HEADER_MIN_US 2000u
/*
 * Learn from the external receiver (requirements 4.14, 4.15; design 8.11 and 10). Same bounded session, decoder, reject
 * rules, deadline and result as amusant_ir_learn_begin (poll with amusant_ir_learn_poll), with these differences:
 *   - leases: IR_RX + AUDIO_EXCL only. No RAIL_5V lease and no rail claim or release: the module is fed from 3V3_L2
 *     (design 10.5), so ADR-6 is involved only through the speaker-amplifier exclusion, which is kept (4.15);
 *   - hardware: rx_open_ext opens the channel on GPIO10, and every exit path closes it through the shared rx_close;
 *   - a capture of a long frame (AMUSANT_IR_EXT_LONG_HEADER_MIN_US) ends the learn with AMUSANT_UNSUPPORTED (learned long
 *     frames are task 24); any other capture that is not one NEC frame is rejected as for the built-in receiver.
 * A port without rx_open_ext answers UNSUPPORTED before any admission. The result has ext = true.
 */
amusant_status_t amusant_ir_ext_learn_begin(amusant_ir_t *ir, uint32_t timeout_ms);
#endif

#if CONFIG_AMUSANT_IR_RAW_DUMP
/*
 * Raw timing dump (amusant_ir_dump.h): same gates, leases (IR_RX + RAIL_5V + AUDIO_EXCL), rail claim, cleanup and retry
 * semantics as amusant_ir_learn_begin, but the receiver is opened with the larger dump buffer and every capture is
 * handed to the port. duration_ms is AMUSANT_IR_DUMP_MIN_MS..MAX_MS (else INVALID before any port call); a port without
 * the dump hooks answers UNSUPPORTED. AMUSANT_PENDING: running, advance with amusant_ir_learn_poll (it ends with OK and
 * dump_reason time or max, or CANCELLED, PREEMPTED, IO_ERROR). Nothing is decoded.
 */
amusant_status_t amusant_ir_dump_begin(amusant_ir_t *ir, uint32_t duration_ms);
#if AMUSANT_IR_EXT_DUMP
/* Capture-only raw dump on the external receiver (G10): no EXT_5V claim, keeps speaker-amp exclusion, 512-symbol buffer. */
amusant_status_t amusant_ir_ext_dump_begin(amusant_ir_t *ir, uint32_t duration_ms);
#endif
void amusant_ir_set_dump_port(amusant_ir_t *ir, const amusant_ir_dump_port_t *port);
#endif

/* Advances a learn session. AMUSANT_PENDING while waiting; any other value is
 * terminal, *out is filled and the service is back in OFF with everything
 * released. Rejected captures (repeat-only, noise, non-NEC) re-arm the
 * receiver until the deadline or AMUSANT_IR_LEARN_MAX_CAPTURES. */
amusant_status_t amusant_ir_learn_poll(amusant_ir_t *ir, amusant_ir_learn_result_t *out);

/* Requests cancellation of the active learn (any task; takes effect at the
 * next poll). No effect when idle. */
void amusant_ir_cancel(amusant_ir_t *ir);

#if AMUSANT_IR_SENDCAP
/*
 * Send-and-capture (design 8.10, requirement 4.13(b)): one IR transaction in two phases. The external receiver is armed first
 * (leases IR_RX + AUDIO_EXCL, the amplifier exclusion kept, no rail for the receiver), then the frame is sent as amusant_ir_send
 * does (the same send path on the built-in LED and the external emitters, repeats 0), the transmission is closed and the rail
 * released, and only then is the capture collected and compared with the frame sent, so the wait for the capture never delays the
 * release. The result is filled whenever AMUSANT_SENT is returned (pass or not); a failed send returns its status with
 * out->mismatch = NO_CAPTURE. sampling = false turns the vout5 sampler off for this transaction. A port without the hooks
 * answers UNSUPPORTED before any admission.
 */
amusant_status_t amusant_ir_sendcap(amusant_ir_t *ir, const amusant_nec_frame_t *frame, bool sampling, amusant_sendcap_result_t *out);
#endif

/*
 * Transmits one validated frame plus `repeats` (<= AMUSANT_NEC_MAX_REPEATS)
 * repeat codes, synchronously with a finite timeout: reserve IR_TX +
 * RAIL_5V, claim EXT_5V, open TX, send, clean up. AMUSANT_SENT only after
 * the RMT transmission completed; it says nothing about the appliance.
 * Invalid frames or repeat counts are refused before any port call.
 */
amusant_status_t amusant_ir_send(amusant_ir_t *ir, const amusant_nec_frame_t *frame, unsigned repeats);

/*
 * Release retry. cleanup() clears each HAVE_* bit only after that release succeeded: a rail release that fails, or
 * a lease release that could not take its lock, leaves the bit (and the lease bits) held, the service back in OFF,
 * and amusant_ir_release_pending() true. The next learn or send retries first and answers AMUSANT_BUSY until it
 * succeeds; amusant_ir_retry_release() is the explicit retry (the broker's bounded idle retry). Nothing is ever
 * released twice. Worker task only, like every other call here.
 */
bool amusant_ir_release_pending(const amusant_ir_t *ir);
/* AMUSANT_OK: nothing (left) to release. AMUSANT_BUSY: still pending, or a transaction is running. */
amusant_status_t amusant_ir_retry_release(amusant_ir_t *ir);
amusant_ir_state_t amusant_ir_state(const amusant_ir_t *ir);
const char *amusant_ir_state_name(amusant_ir_state_t s);

#ifdef __cplusplus
}
#endif

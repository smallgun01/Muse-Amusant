/*
 * Amusant v2 (Jellii Unleashed): external IR emitters on the Grove white pin (owner's Seeed cable), GPIO9 (CONFIG_AMUSANT_IR_EXT_TX, task 21;
 * requirements 4.9 to 4.13, design.md sections 8.4, 8.5, 8.9 and 8.11).
 *
 * This layer owns two things and nothing else:
 *   1. GPIO9, an output only. Low from boot, again at every rail claim, connected to the RMT TX signal of the built-in
 *      LED's channel only while the channel is open, and back to plain output-low on every exit path. It has no reference to
 *      any other pin: the port below has one function that writes a pin (pin_low), one that connects it to the one RMT TX
 *      signal read from the built-in pad (pin_connect) and one that reads that signal (tx_signal, the built-in pad's own
 *      route: no write). GPIO10 belongs to the receiver gate and is never named here.
 *   2. The send-time sampler of vout5_mv (requirement 4.13(d), design 8.5): timestamps, gap computation and the pass rule.
 *
 * Plain C, no ESP-IDF dependency: the ESP binding (amusant_ir_esp.c, amusant_ir_ext_tx_esp.c) implements the port with the
 * GPIO, RMT and board seams; the host test (tests/v2/amusant_ir_ext_tx_test.c) with a fake port that records every call.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "amusant_grove_pins.h"
#include "amusant_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AMUSANT_IR_EXT_TX_GPIO AMUSANT_GROVE_G9_GPIO

/* The ESP32-S3 RMT TX signal indexes (soc/gpio_sig_map.h: RMT_SIG_OUT0_IDX .. RMT_SIG_OUT3_IDX). A read-back outside this
 * range is not an RMT TX signal and the send fails before anything is transmitted. */
#define AMUSANT_EXT_TX_SIG_MIN 81
#define AMUSANT_EXT_TX_SIG_MAX 84

/* Sampler schedule and pass rule (requirement 4.13(d), design 8.5). */
#define AMUSANT_TX_SAMPLE_PERIOD_MS 10u     /* one sample per slice of the transmission wait, and per slice of the settle */
#define AMUSANT_TX_SAMPLE_LOCK_MS 5u        /* board lock wait of one sample */
#define AMUSANT_TX_SAMPLE_GAP_MAX_US 20000u /* a larger gap is a failed measurement */
#define AMUSANT_TX_SAMPLE_VMIN_MV 4600      /* a smaller minimum fails */

typedef enum {
    AMUSANT_TX_GAP_NONE = 0,
    AMUSANT_TX_GAP_ON_FIRST, /* rail-on to the first sample */
    AMUSANT_TX_GAP_BETWEEN,  /* two consecutive samples */
    AMUSANT_TX_GAP_LAST_OFF, /* last sample to rail-off */
} amusant_tx_gap_where_t;

enum { /* amusant_tx_report_t.fail bits */
    AMUSANT_TX_FAIL_COUNT = 1u << 0, /* no sample at all */
    AMUSANT_TX_FAIL_GAP = 1u << 1,   /* the largest gap is over AMUSANT_TX_SAMPLE_GAP_MAX_US */
    AMUSANT_TX_FAIL_VMIN = 1u << 2,  /* the minimum is under AMUSANT_TX_SAMPLE_VMIN_MV */
};

typedef struct {
    bool valid;      /* a send was measured (false: nothing to report) */
    bool sampling;   /* the sampler was enabled for this send (false: bench nosample; the numbers are empty) */
    uint32_t samples;
    uint32_t failed_reads; /* reads that failed or timed out on the lock: no sample, so a longer gap */
    int32_t vout5_min_mv;   /* -1 without a sample */
    int32_t vout5_first_mv; /* -1 without a sample (diagnostic only; does not change pass) */
    int32_t vout5_max_mv;   /* -1 without a sample (diagnostic only; does not change pass) */
    int32_t vout5_last_mv;  /* -1 without a sample (diagnostic only; does not change pass) */
    uint32_t gap_max_us;
    amusant_tx_gap_where_t gap_where;
    uint8_t fail;    /* AMUSANT_TX_FAIL_* bits */
    bool pass;       /* sampling && fail == 0 */
} amusant_tx_report_t;

typedef struct {
    /* Pin side. All three are the only pin operations of the gate. */
    /* GPIO9 as a plain GPIO output driven low, disconnected from every peripheral signal (level first, then the route, then
     * the direction, so no glitch). Idempotent. */
    amusant_status_t (*pin_low)(void *ctx, int gpio);
    /* The peripheral signal index that drives the built-in LED pad right now (gpio_get_io_config sig_out). Read only. */
    amusant_status_t (*tx_signal)(void *ctx, int *sig);
    /* Routes `gpio` (an output already) to the peripheral signal `sig`, not inverted (esp_rom_gpio_connect_out_signal). */
    amusant_status_t (*pin_connect)(void *ctx, int gpio, int sig);
    /* Sampler side. */
    /* One read of the 5VOUT ADC under the board lock, waiting at most lock_wait_ms for it. OK with *mv, TIMEOUT when the
     * lock was not free in time, another status for a failed read. Never a write. */
    amusant_status_t (*read_vout5)(void *ctx, uint32_t lock_wait_ms, int32_t *mv);
    int64_t (*now_us)(void *ctx); /* esp_timer_get_time() */
    /* Waits for the running transmission to finish for at most ms: OK done, TIMEOUT not done yet, another status an error. */
    amusant_status_t (*wait_slice)(void *ctx, uint32_t ms);
    void (*delay_us)(void *ctx, uint32_t us);
    void *ctx;
} amusant_ir_ext_tx_port_t;

typedef struct {
    bool begun, ended;
    int64_t on_us, last_us;
    uint32_t samples, failed_reads;
    int32_t vmin_mv, vfirst_mv, vmax_mv, vlast_mv;
    uint32_t gap_max_us;
    amusant_tx_gap_where_t gap_where;
} amusant_tx_sampler_t;

typedef struct {
    bool failed;        /* the pin could not be configured: every send fails closed (design 8.11) */
    bool connected;     /* GPIO9 is routed to the RMT TX signal */
    bool send_active;   /* this transaction opened the TX channel: it is a send, so it has a report */
    bool sampling;      /* the sampler is enabled (default true; the bench can turn it off for one transaction) */
    bool report_ready;
    amusant_tx_sampler_t smp;
    amusant_tx_report_t report;
} amusant_ir_ext_tx_t;

void amusant_ir_ext_tx_init(amusant_ir_ext_tx_t *x);

/* Boot: GPIO9 output-low. A failure marks the gate failed and returns IO_ERROR; it never aborts the boot. */
amusant_status_t amusant_ir_ext_tx_boot(amusant_ir_ext_tx_t *x, const amusant_ir_ext_tx_port_t *port);

/* A rail claim succeeded (any transaction, a built-in-receiver learn included, because it powers the modules): drive GPIO9
 * low again and start the sampler (rail_on_us = the time of the claim) with its first sample. No call for a denied or busy
 * rail: the caller does not reach this. */
void amusant_ir_ext_tx_claimed(amusant_ir_ext_tx_t *x, const amusant_ir_ext_tx_port_t *port, int64_t rail_on_us);

/* tx_open, right after rmt_new_tx_channel succeeded: marks the transaction as a send, reads the RMT TX signal index of the
 * built-in pad, validates it (81..84) and connects GPIO9 to it. OK, or IO_ERROR (gate failed, read-back failed or not an RMT
 * TX signal, connect failed): the caller closes the channel and nothing was transmitted. */
amusant_status_t amusant_ir_ext_tx_open(amusant_ir_ext_tx_t *x, const amusant_ir_ext_tx_port_t *port);

/* Waits (sampling) until the absolute time until_us: the TX settle after the rail came on. */
void amusant_ir_ext_tx_settle(amusant_ir_ext_tx_t *x, const amusant_ir_ext_tx_port_t *port, int64_t until_us);

/* The transmission wait of every send path: slices of AMUSANT_TX_SAMPLE_PERIOD_MS with one sample after each slice, the
 * last one after the transmission is done. OK, TIMEOUT when timeout_ms passed, or the wait's own error. Sampling never changes
 * the result. */
amusant_status_t amusant_ir_ext_tx_wait_done(amusant_ir_ext_tx_t *x, const amusant_ir_ext_tx_port_t *port, uint32_t timeout_ms);

/* tx_close (every exit path, before the channel is disabled and deleted): GPIO9 back to plain output-low. A no-op when it
 * was not connected. Safe to call twice. */
void amusant_ir_ext_tx_close(amusant_ir_ext_tx_t *x, const amusant_ir_ext_tx_port_t *port);

/* Just before the rail release call: ends the sampler (the last gap runs to now) and makes the report. Once per transaction;
 * a retry of a failed release does nothing. A transaction that never opened the TX channel (a learn) has no report. */
void amusant_ir_ext_tx_release_begin(amusant_ir_ext_tx_t *x, const amusant_ir_ext_tx_port_t *port);

/* After the release call returned (whatever its result): true once per measured send, with the report. */
bool amusant_ir_ext_tx_take_report(amusant_ir_ext_tx_t *x, amusant_tx_report_t *out);

/* The bench can turn the sampler off for one transaction (design 8.10: the waveform run is repeated once without it). */
void amusant_ir_ext_tx_set_sampling(amusant_ir_ext_tx_t *x, bool on);

/* Pure helpers (also used by the tests). */
void amusant_tx_sampler_begin(amusant_tx_sampler_t *s, int64_t rail_on_us);
void amusant_tx_sampler_add(amusant_tx_sampler_t *s, int64_t t_us, int32_t mv); /* ignored without begin or after end */
void amusant_tx_sampler_end(amusant_tx_sampler_t *s, int64_t off_us);
void amusant_tx_sampler_report(const amusant_tx_sampler_t *s, bool sampling, amusant_tx_report_t *out);
const char *amusant_tx_gap_where_name(amusant_tx_gap_where_t w);
/* One bounded wired line (no newline): "samples=N vout5_min_mv=M first=F max=X last=L gap_max_us=G where=W failed_reads=R
 * result=PASS|FAIL:reasons". Returns the length (snprintf semantics, never more than cap - 1 stored). */
int amusant_tx_report_format(const amusant_tx_report_t *r, char *buf, unsigned cap);

#ifdef __cplusplus
}
#endif

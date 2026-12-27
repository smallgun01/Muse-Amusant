/*
 * Amusant v2: ESP-IDF binding of the IR service and the action broker.
 * Compiled only with CONFIG_AMUSANT_IR (components/amusant/CMakeLists.txt).
 *
 * Ownership (docs/v2/ir-service.md section 3):
 * - PMIC, EXT_5V and the speaker amp: the board (amusant_board.h), never here.
 * - RMT TX (GPIO46) and RX (GPIO42) channels, their encoder and symbol
 *   buffers: created by port_*_open at the start of one learn or send and
 *   deleted by port_*_close on every path (the service's cleanup).
 * - Broker, IR service and lease state: one PSRAM allocation on first use.
 * - Worker task: started by the first submit, exits when idle.
 * Lock order: worker lock -> broker lock -> lease lock. No lock is held
 * across I2C or RMT calls except the board's own PMIC lock inside the board.
 */
#include "amusant_ir_esp.h"

#include <string.h>

#include "amusant_board.h"
#include "amusant_records.h"
#if CONFIG_AMUSANT_IR_PRESETS || CONFIG_AMUSANT_IR_LEARN_LONG
#include "amusant_ir_long.h"
#endif
#if CONFIG_AMUSANT_IR_LEARN_LONG
#include "amusant_store_esp.h"
#endif
#if CONFIG_AMUSANT_IR_BENCH
#include "amusant_ir_bench.h"
#endif
#if CONFIG_AMUSANT_IR_RAW_DUMP
#include <stdio.h>
#include "amusant_ir_dump.h"
#endif
#if CONFIG_AMUSANT_IR_EXT_RX
#include "amusant_ir_ext_rx.h"
#endif
#if CONFIG_AMUSANT_IR_EXT_TX
#include "amusant_ir_ext_tx.h"
#include "amusant_ir_ext_tx_esp.h"
#include "esp_bit_defs.h"
#include "esp_private/startup_internal.h"
#endif
#include "driver/gpio.h"
#include "driver/rmt_encoder.h"
#include "driver/rmt_rx.h"
#include "driver/rmt_tx.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"

_Static_assert(sizeof(rmt_symbol_word_t) == sizeof(uint32_t), "amusant_nec packs rmt_symbol_word_t words");

static const char *TAG = "amusant_ir";

#define IR_RESOLUTION_HZ 1000000u /* 1 us per tick, as the vendor example */
#define IR_RX_MEM_SYMBOLS 128u    /* vendor RX example: 128 (3 RX blocks on the S3, so a 34-symbol NEC frame needs no ping-pong) */
#define IR_TX_MEM_SYMBOLS 48u     /* one ESP32-S3 RMT block (SOC_RMT_MEM_WORDS_PER_CHANNEL); the TX path is unchanged */
#define IR_RX_MIN_NS 1000u        /* glitch filter, vendor example */
#define IR_RX_MAX_NS 20000000u    /* vendor example: idle after 20 ms ends a capture (longest NEC level is 9 ms) */
#define IR_CARRIER_HZ 38000u
#define IR_CARRIER_DUTY 0.33f
#define LOCK_WAIT_MS 100u
#define WORKER_PRIORITY 2

#if CONFIG_AMUSANT_IR_RAIL_ALLOWED
#define IR_RAIL_ALLOWED true
#else
#define IR_RAIL_ALLOWED false
#endif

typedef struct {
    amusant_lease_mgr_t leases;
    amusant_ir_t ir;
    amusant_broker_t broker;
} ir_state_t;

static ir_state_t *s_st;
static StaticSemaphore_t s_lease_lock_buf, s_broker_lock_buf, s_worker_lock_buf;
static SemaphoreHandle_t s_lease_lock, s_broker_lock, s_worker_lock;
static TaskHandle_t s_worker;
static portMUX_TYPE s_init_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile int s_init; /* 0 none, 1 in progress, 2 done, -1 failed */
/* Record resolvers (amusant_records.h has the concurrency intent): registered from any task, possibly before the IR
 * state exists, so the table is static and guarded by a spinlock (a copy of three pairs, never held across a call). */
static portMUX_TYPE s_rec_mux = portMUX_INITIALIZER_UNLOCKED;
static bool rec_lock(void *ctx)
{
    (void)ctx;
    portENTER_CRITICAL(&s_rec_mux);
    return true;
}
static void rec_unlock(void *ctx)
{
    (void)ctx;
    portEXIT_CRITICAL(&s_rec_mux);
}
static amusant_records_t s_records = {.lk = {rec_lock, rec_unlock, NULL}};

/* RMT: valid only between a port_*_open and its port_*_close. */
static rmt_channel_handle_t s_rx_ch, s_tx_ch;
static rmt_encoder_handle_t s_tx_enc;
static rmt_symbol_word_t *s_rx_buf, *s_tx_buf;
static bool s_rx_enabled, s_tx_enabled;
static volatile bool s_rx_done;
static volatile size_t s_rx_n;
/* Receive buffer size in symbols of the open channel: AMUSANT_IR_RX_MAX_WORDS for a learn, AMUSANT_IR_DUMP_RX_WORDS for
 * the raw dump (set by the open that allocated s_rx_buf). */
static size_t s_rx_cap = AMUSANT_IR_RX_MAX_WORDS;
#if CONFIG_AMUSANT_IR_RAW_DUMP
/* Raw dump: one stashed capture and one chunk line, allocated by port_rx_open_dump, freed by port_rx_close. */
static uint32_t *s_dump_words;
static char *s_dump_line;
static size_t s_dump_n;
static uint32_t s_dump_t_ms;
#endif
/* Internal pull-up on the IR receiver output pin (GPIO42). The VSOP38338 output reaches the pad through a 10 k / 20 k
 * divider (ir-service.md 2.1), so the idle level is marginal without a pull-up; the vendor stack enables one for this
 * pad. The RMT driver does not touch pulls: the pull is applied after the channel exists (the driver has just set the
 * pad function) and restored in port_rx_close. Never applied to the TX pin (GPIO46: strapping pin, external pull-down). */
static bool s_rx_pull_applied, s_rx_prev_pu, s_rx_prev_pd;
/* esp_timer time at which the current transaction's EXT_5V claim succeeded; 0: no claim. The settles count from it. */
static int64_t s_rail_on_us;
#if CONFIG_AMUSANT_IR_EXT_TX
/* ---- external emitters on GPIO9 (CONFIG_AMUSANT_IR_EXT_TX; amusant_ir_ext_tx.h, design 8.4, 8.5 and 8.11) ----
 * The pin operations are amusant_ir_ext_tx_esp.c's (this file makes no GPIO output call); the rest of the port is here, next
 * to the RMT channel it waits on. Sampling reads the PMIC through the board seam only (read only, under the board lock). */
static amusant_ir_ext_tx_t s_xtx = {.sampling = true};
static amusant_tx_report_t s_xtx_last; /* the last measured send, for the wired status line */
static amusant_status_t map_rmt(esp_err_t e);
static amusant_status_t xtx_read_vout5(void *ctx, uint32_t lock_wait_ms, int32_t *mv)
{
    (void)ctx;
    esp_err_t e = amusant_board_vout5_sample(lock_wait_ms, mv);
    return e == ESP_OK ? AMUSANT_OK : e == ESP_ERR_TIMEOUT ? AMUSANT_TIMEOUT : AMUSANT_IO_ERROR;
}
static int64_t xtx_now_us(void *ctx)
{
    (void)ctx;
    return esp_timer_get_time();
}
static amusant_status_t xtx_wait_slice(void *ctx, uint32_t ms)
{
    (void)ctx;
    return s_tx_ch ? map_rmt(rmt_tx_wait_all_done(s_tx_ch, (int)ms)) : AMUSANT_IO_ERROR;
}
static void xtx_delay_us(void *ctx, uint32_t us)
{
    (void)ctx;
    uint32_t ms = (us + 999u) / 1000u;
    vTaskDelay(pdMS_TO_TICKS(ms ? ms : 1u));
}
static const amusant_ir_ext_tx_port_t k_xtx_port = {
    .pin_low = amusant_ir_ext_tx_esp_pin_low,
    .tx_signal = amusant_ir_ext_tx_esp_tx_signal,
    .pin_connect = amusant_ir_ext_tx_esp_pin_connect,
    .read_vout5 = xtx_read_vout5,
    .now_us = xtx_now_us,
    .wait_slice = xtx_wait_slice,
    .delay_us = xtx_delay_us,
    .ctx = NULL,
};
/* Boot: GPIO9 output-low (design 8.11). A failure marks the gate failed (every send then fails closed); it never aborts the boot. */
ESP_SYSTEM_INIT_FN(amusant_ext_tx_boot, SECONDARY, BIT(0), 300)
{
    if (amusant_ir_ext_tx_boot(&s_xtx, &k_xtx_port) != AMUSANT_OK) {
        ESP_LOGE("amusant_ir", "GPIO9 could not be driven low at boot: external emitter sends will fail closed");
    }
    return ESP_OK;
}
/* After the release call returned: the one wired line of the send's sampling, and the copy for the status line. */
static void xtx_publish(void)
{
    amusant_tx_report_t rep;
    if (amusant_ir_ext_tx_take_report(&s_xtx, &rep)) {
        s_xtx_last = rep;
#if CONFIG_AMUSANT_IR_BENCH
        amusant_ir_bench_tx_report(&rep);
#endif
    }
}
void amusant_ir_esp_tx_last(amusant_tx_report_t *out)
{
    *out = s_xtx_last;
}
#endif
#if CONFIG_AMUSANT_IR_BENCH
/* Wired bench diagnostic state, reset at the first port call of each learn (bench_reset) and read by the summary. */
static const uint16_t k_pin_sample_ms[AMUSANT_IR_PIN_SAMPLES] = {1, 10, 50, 100, 200, 500};
static volatile int8_t s_pin_open = -1, s_pin_close = -1; /* GPIO42 level after the receiver settled / just before close */
static int8_t s_pin_pre = -1, s_pin_ms[AMUSANT_IR_PIN_SAMPLES];
static volatile uint32_t s_rmt_syms, s_pin_toggles;
static volatile int8_t s_pin_last = -1;
static volatile bool s_pull_up_on;
static uint32_t s_settle_ms, s_settle_discards, s_settle_syms, s_settle_edges;
static amusant_ir_esp_pad_t s_pad_pre, s_pad_rx;
static amusant_board_pmic_snap_t s_pmic_pre, s_pmic_open, s_pmic_close; /* -1 fields: not read */
static void bench_reset(void)
{
    s_pin_open = s_pin_close = s_pin_pre = -1;
    memset(s_pin_ms, 0xFF, sizeof(s_pin_ms)); /* -1 */
    s_rmt_syms = s_pin_toggles = 0;
    s_pin_last = -1;
    s_pull_up_on = false;
    s_settle_ms = s_settle_discards = s_settle_syms = s_settle_edges = 0;
    memset(&s_pad_pre, 0xFF, sizeof(s_pad_pre));
    memset(&s_pad_rx, 0xFF, sizeof(s_pad_rx));
    memset(&s_pmic_pre, 0xFF, sizeof(s_pmic_pre)); /* every int16_t / int32_t field -1 */
    memset(&s_pmic_open, 0xFF, sizeof(s_pmic_open));
    memset(&s_pmic_close, 0xFF, sizeof(s_pmic_close));
}
/* Read-only PMIC snapshot under the board lock (ADR-6); fields it could not read stay -1. */
static void pmic_snap(amusant_board_pmic_snap_t *s)
{
    (void)amusant_board_pmic_snapshot(s);
}
static void pad_read(amusant_ir_esp_pad_t *p)
{
    gpio_io_config_t c;
    if (gpio_get_io_config(AMUSANT_IR_RX_GPIO, &c) == ESP_OK) {
        p->pu = c.pu;
        p->pd = c.pd;
        p->ie = c.ie;
        p->fun = (int8_t)(c.fun_sel > 127u ? 127u : c.fun_sel);
    } else {
        memset(p, 0xFF, sizeof(*p));
    }
}
/* Level segments (each starts with an edge) in a capture; a symbol's zero duration is the end marker. */
static uint32_t count_edges(const rmt_symbol_word_t *w, size_t n)
{
    uint32_t e = 0;
    for (size_t i = 0; i < n; i++) {
        e += (w[i].duration0 ? 1u : 0u) + (w[i].duration1 ? 1u : 0u);
    }
    return e;
}
#endif

uint32_t amusant_ir_esp_now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static bool mtx_lock(void *ctx)
{
    return xSemaphoreTake((SemaphoreHandle_t)ctx, pdMS_TO_TICKS(LOCK_WAIT_MS)) == pdTRUE;
}

static void mtx_unlock(void *ctx)
{
    xSemaphoreGive((SemaphoreHandle_t)ctx);
}

/* ------------------------------------------------------------ board seam */

static amusant_status_t map_board(esp_err_t e)
{
    switch (e) {
    case ESP_OK: return AMUSANT_OK;
    case ESP_ERR_NOT_ALLOWED: return AMUSANT_DENIED;      /* external 5 V present */
    case ESP_ERR_INVALID_STATE: return AMUSANT_UNAVAILABLE;
    case ESP_ERR_TIMEOUT: return AMUSANT_BUSY;
    case ESP_ERR_NO_MEM: return AMUSANT_RESOURCE_LOW;
    default: return AMUSANT_IO_ERROR;
    }
}

static amusant_status_t port_rail_claim(void *ctx)
{
    (void)ctx;
#if CONFIG_AMUSANT_IR_BENCH
    pmic_snap(&s_pmic_pre); /* boost still off here: PWR_SRC is meaningful (USB/VBUS present?) */
    pad_read(&s_pad_pre);   /* the pad as found, before any IR code configured it */
    if (s_pad_pre.ie == 0) {
        gpio_input_enable(AMUSANT_IR_RX_GPIO); /* input only (no pull, no output): makes the level readable */
    }
    s_pin_pre = (int8_t)gpio_get_level(AMUSANT_IR_RX_GPIO); /* receiver unpowered */
#endif
    s_rail_on_us = 0;
    esp_err_t e = amusant_board_rail_claim();
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "EXT_5V claim refused: %s", esp_err_to_name(e));
    } else {
        s_rail_on_us = esp_timer_get_time();
#if CONFIG_AMUSANT_IR_EXT_TX
        /* a claim succeeded (a send, or a built-in-receiver learn, which also powers the modules): GPIO9 low again, and the
         * sampler starts with its first sample right now (design 8.5, 8.11) */
        amusant_ir_ext_tx_claimed(&s_xtx, &k_xtx_port, s_rail_on_us);
#endif
    }
    return map_board(e);
}

/* Waits until `ms` after the rail came on (no wait without a claim or once that time has passed). */
static void wait_after_rail(uint32_t ms)
{
    if (!s_rail_on_us) {
        return;
    }
    int64_t left_us = s_rail_on_us + (int64_t)ms * 1000 - esp_timer_get_time();
    if (left_us > 0) {
        vTaskDelay(pdMS_TO_TICKS((uint32_t)((left_us + 999) / 1000)));
    }
}

static amusant_status_t port_rail_release(void *ctx)
{
    (void)ctx;
#if CONFIG_AMUSANT_IR_EXT_TX
    amusant_ir_ext_tx_release_begin(&s_xtx, &k_xtx_port); /* the sampler stops here: rail-off time, then the release call */
#endif
    esp_err_t e = amusant_board_rail_release();
#if CONFIG_AMUSANT_IR_EXT_TX
    xtx_publish(); /* after the release call, whatever it returned: printing never delays the release */
#endif
    if (e == ESP_ERR_INVALID_STATE) {
        s_rail_on_us = 0; /* no claim was held: nothing to retry */
        return AMUSANT_OK;
    }
    if (e != ESP_OK) {
        /* The board kept the claim (the rail may still be on) and latched the fault; the service keeps the
         * transaction's rail bit and retries (amusant_ir.c cleanup, amusant_broker.c release_retry). */
        ESP_LOGE(TAG, "EXT_5V release failed: %s (claim kept, rail fault latched, will retry)", esp_err_to_name(e));
        amusant_status_t st = map_board(e);
        return st == AMUSANT_OK ? AMUSANT_IO_ERROR : st;
    }
    s_rail_on_us = 0;
    return AMUSANT_OK;
}

static amusant_status_t port_audio_begin(void *ctx, uint32_t *epoch)
{
    (void)ctx;
#if CONFIG_AMUSANT_IR_BENCH
    bench_reset(); /* first port call of a learn: the summary never shows an earlier learn */
#endif
    esp_err_t e = amusant_board_amp_exclusion_begin(epoch);
    return e == ESP_ERR_INVALID_STATE ? AMUSANT_BUSY : map_board(e); /* speaker in use: audio wins */
}

static void port_audio_end(void *ctx)
{
    (void)ctx;
    amusant_board_amp_exclusion_end();
}

static bool port_audio_preempted(void *ctx, uint32_t epoch)
{
    (void)ctx;
    return amusant_board_amp_preempted(epoch);
}

/* ------------------------------------------------------------ RMT RX */

static bool rx_done_cb(rmt_channel_handle_t ch, const rmt_rx_done_event_data_t *ed, void *ctx)
{
    (void)ch;
    (void)ctx;
    s_rx_n = ed->num_symbols;
#if CONFIG_AMUSANT_IR_BENCH
    s_rmt_syms += (uint32_t)ed->num_symbols;
#endif
    s_rx_done = true;
    return false; /* the worker polls; nothing to wake */
}

static amusant_status_t map_rmt(esp_err_t e)
{
    return e == ESP_OK ? AMUSANT_OK : e == ESP_ERR_NO_MEM ? AMUSANT_RESOURCE_LOW
                                    : e == ESP_ERR_NOT_FOUND ? AMUSANT_BUSY /* no free channel */
                                    : e == ESP_ERR_TIMEOUT ? AMUSANT_TIMEOUT : AMUSANT_IO_ERROR;
}

#if CONFIG_AMUSANT_IR_EXT_RX
/* ---- external receiver on GPIO10 (CONFIG_AMUSANT_IR_EXT_RX; amusant_ir_ext_rx.h, design 8.11 and 10.6) ----
 * The only code of this gate that touches the pin. It never sets a direction, a level or an output signal: the RMT
 * driver makes the pad an input when it creates the channel (v6.0.3 rmt_rx.c: function GPIO, input enable, input signal
 * routed; no pull change), deleting the channel routes the signal back to constant zero, and ext_pin_release gives the
 * pad back as an unconfigured input. Nothing here runs at boot, during a send or during a built-in learn. */
static amusant_ir_ext_rx_t s_ext;
#if CONFIG_AMUSANT_IR_BENCH
static volatile int8_t s_ext_open_lvl = -1, s_ext_close_lvl = -1; /* GPIO10 level once the channel is armed / before it is closed */
#endif

static amusant_status_t ext_channel_open(void *ctx, int gpio)
{
    (void)ctx;
    const rmt_rx_channel_config_t cfg = {
        .gpio_num = gpio,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = IR_RESOLUTION_HZ,
        .mem_block_symbols = IR_RX_MEM_SYMBOLS,
    };
    /* No internal pull is applied: the module's S1 has its own pull-up to its 3.3 V supply (design 10.3). */
    esp_err_t e = rmt_new_rx_channel(&cfg, &s_rx_ch);
    if (e == ESP_OK) {
        const rmt_rx_event_callbacks_t cbs = {.on_recv_done = rx_done_cb};
        e = rmt_rx_register_event_callbacks(s_rx_ch, &cbs, NULL);
    }
    if (e == ESP_OK) {
        e = rmt_enable(s_rx_ch);
        s_rx_enabled = e == ESP_OK;
    }
#if CONFIG_AMUSANT_IR_BENCH
    s_ext_open_lvl = e == ESP_OK ? (int8_t)gpio_get_level((gpio_num_t)gpio) : -1;
    s_ext_close_lvl = -1;
    s_pin_last = s_ext_open_lvl; /* the activity count of rx_take starts from this level */
#endif
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "external RX open failed: %s", esp_err_to_name(e));
    }
    return map_rmt(e);
}

static void ext_channel_close(void *ctx, int gpio)
{
    (void)ctx;
    (void)gpio;
    if (s_rx_ch) {
#if CONFIG_AMUSANT_IR_BENCH
        s_ext_close_lvl = (int8_t)gpio_get_level((gpio_num_t)gpio);
#endif
        if (s_rx_enabled) {
            rmt_disable(s_rx_ch); /* also stops a pending receive */
            s_rx_enabled = false;
        }
        rmt_del_channel(s_rx_ch);
        s_rx_ch = NULL;
    }
}

/* gpio_reset_pin (v6.0.3): interrupt off, pull-up ON for an output-capable pad ("not floating", power saving), pull-down
 * off, input disabled, output disabled, GPIO function. The pull-up is then switched off again: the pad is left with no pull,
 * input and output disabled, which is the electrical state of an unused pad. */
static void ext_pin_release(void *ctx, int gpio)
{
    (void)ctx;
    gpio_reset_pin((gpio_num_t)gpio);
    gpio_pullup_dis((gpio_num_t)gpio);
}

static const amusant_ir_ext_rx_port_t k_ext_port = {
    .channel_open = ext_channel_open,
    .channel_close = ext_channel_close,
    .pin_release = ext_pin_release,
    .ctx = NULL,
};
#endif

static void port_rx_close(void *ctx)
{
    (void)ctx;
#if CONFIG_AMUSANT_IR_EXT_RX
    amusant_ir_ext_rx_close(&s_ext, &k_ext_port); /* the external receiver's channel and pin first; a no-op when it is not open */
#endif
    if (s_rx_ch) {
#if CONFIG_AMUSANT_IR_BENCH
        s_pin_close = (int8_t)gpio_get_level(AMUSANT_IR_RX_GPIO);
        pmic_snap(&s_pmic_close);
#endif
        if (s_rx_enabled) {
            rmt_disable(s_rx_ch); /* also stops a pending receive */
            s_rx_enabled = false;
        }
        rmt_del_channel(s_rx_ch);
        s_rx_ch = NULL;
    }
    if (s_rx_pull_applied) {
        /* back to the state found at open: no pull is left behind once IR is off */
        gpio_set_pull_mode(AMUSANT_IR_RX_GPIO, s_rx_prev_pu ? (s_rx_prev_pd ? GPIO_PULLUP_PULLDOWN : GPIO_PULLUP_ONLY)
                                                              : (s_rx_prev_pd ? GPIO_PULLDOWN_ONLY : GPIO_FLOATING));
        s_rx_pull_applied = false;
    }
    heap_caps_free(s_rx_buf);
    s_rx_buf = NULL;
#if CONFIG_AMUSANT_IR_RAW_DUMP
    heap_caps_free(s_dump_words);
    heap_caps_free(s_dump_line);
    s_dump_words = NULL;
    s_dump_line = NULL;
    s_dump_n = 0;
#endif
    s_rx_cap = AMUSANT_IR_RX_MAX_WORDS;
    s_rx_done = false;
    s_rx_n = 0;
}

static const rmt_receive_config_t k_rx_cfg = {
    .signal_range_min_ns = IR_RX_MIN_NS,
    .signal_range_max_ns = IR_RX_MAX_NS,
};

/* Receiver power-up with the channel already listening: until AMUSANT_IR_RX_SETTLE_MS after the rail came on, every
 * capture is discarded (bench: counted as the no-remote noise baseline, GPIO42 sampled at fixed times), then the
 * channel is stopped (rmt_disable also ends a pending receive) and enabled again, so the service's first rx_arm starts
 * from a clean channel and nothing captured during the power-up reaches the decoder. */
static esp_err_t rx_settle(void)
{
    if (!s_rail_on_us) {
        s_rail_on_us = esp_timer_get_time(); /* not expected (the claim comes first): settle from now */
    }
    const int64_t until = s_rail_on_us + (int64_t)AMUSANT_IR_RX_SETTLE_MS * 1000;
    const size_t bytes = s_rx_cap * sizeof(rmt_symbol_word_t);
#if CONFIG_AMUSANT_IR_BENCH
    unsigned next = 0;
#endif
    s_rx_done = false;
    esp_err_t e = rmt_receive(s_rx_ch, s_rx_buf, bytes, &k_rx_cfg);
    while (e == ESP_OK) {
        int64_t now = esp_timer_get_time();
#if CONFIG_AMUSANT_IR_BENCH
        while (next < AMUSANT_IR_PIN_SAMPLES && now >= s_rail_on_us + (int64_t)k_pin_sample_ms[next] * 1000) {
            s_pin_ms[next++] = (int8_t)gpio_get_level(AMUSANT_IR_RX_GPIO);
        }
#endif
        if (s_rx_done) {
#if CONFIG_AMUSANT_IR_BENCH
            size_t n = s_rx_n > s_rx_cap ? s_rx_cap : s_rx_n;
            s_settle_discards++;
            s_settle_syms += (uint32_t)n;
            s_settle_edges += count_edges(s_rx_buf, n);
#endif
            s_rx_done = false;
            e = rmt_receive(s_rx_ch, s_rx_buf, bytes, &k_rx_cfg); /* discarded: keep listening */
            continue;
        }
        if (now >= until) {
            break;
        }
        vTaskDelay(1);
    }
    if (s_rx_enabled) {
        rmt_disable(s_rx_ch);
        s_rx_enabled = false;
    }
    if (e == ESP_OK) {
        e = rmt_enable(s_rx_ch);
        s_rx_enabled = e == ESP_OK;
    }
    s_rx_done = false;
    s_rx_n = 0;
#if CONFIG_AMUSANT_IR_BENCH
    s_settle_ms = (uint32_t)((esp_timer_get_time() - s_rail_on_us) / 1000);
#endif
    return e;
}

static amusant_status_t port_rx_open(void *ctx)
{
    s_rx_buf = heap_caps_calloc(s_rx_cap, sizeof(rmt_symbol_word_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!s_rx_buf) {
        return AMUSANT_RESOURCE_LOW;
    }
    const rmt_rx_channel_config_t cfg = {
        .gpio_num = AMUSANT_IR_RX_GPIO,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = IR_RESOLUTION_HZ,
        .mem_block_symbols = IR_RX_MEM_SYMBOLS,
    };
    gpio_io_config_t prev = {0};
    bool have_prev = gpio_get_io_config(AMUSANT_IR_RX_GPIO, &prev) == ESP_OK;
    esp_err_t e = rmt_new_rx_channel(&cfg, &s_rx_ch);
    if (e == ESP_OK) {
        /* after the channel exists: the pad is configured and nothing resets the pull again */
        s_rx_prev_pu = have_prev && prev.pu;
        s_rx_prev_pd = have_prev && prev.pd;
        s_rx_pull_applied = true; /* restored by port_rx_close even if a later step fails */
        e = gpio_set_pull_mode(AMUSANT_IR_RX_GPIO, GPIO_PULLUP_ONLY);
    }
    if (e == ESP_OK) {
        const rmt_rx_event_callbacks_t cbs = {.on_recv_done = rx_done_cb};
        e = rmt_rx_register_event_callbacks(s_rx_ch, &cbs, NULL);
    }
    if (e == ESP_OK) {
        e = rmt_enable(s_rx_ch);
        s_rx_enabled = e == ESP_OK;
    }
#if CONFIG_AMUSANT_IR_BENCH
    pad_read(&s_pad_rx); /* proves the pull-up survived the channel setup */
    s_pull_up_on = s_rx_pull_applied;
#endif
    if (e == ESP_OK) {
        e = rx_settle();
    }
#if CONFIG_AMUSANT_IR_BENCH
    s_pin_open = (int8_t)gpio_get_level(AMUSANT_IR_RX_GPIO);
    s_pin_close = -1;
    s_pin_last = s_pin_open;
    pmic_snap(&s_pmic_open);
#endif
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "RX open failed: %s", esp_err_to_name(e));
        port_rx_close(ctx);
    }
    return map_rmt(e);
}

#if CONFIG_AMUSANT_IR_EXT_RX
/* The external receiver's open (amusant_ir_port_t.rx_open_ext): the learn's receive buffer, then the channel on GPIO10.
 * No rail claim and no settle: the module is fed from 3V3_L2, not from EXT_5V (design 10.5). rx_arm, rx_take and rx_close
 * are the shared ones; rx_close deletes the channel and releases the pin. A failed open frees what it took. */
static amusant_status_t port_rx_open_ext(void *ctx)
{
    (void)ctx;
#if CONFIG_AMUSANT_IR_LEARN_LONG
    /* Task 24: transient RX buffer large enough for AC344 (<=400 pairs), freed on every path by port_rx_close. */
    if (s_rx_cap < AMUSANT_LONG_LEARN_RX_WORDS) {
        s_rx_cap = AMUSANT_LONG_LEARN_RX_WORDS;
    }
#endif
    s_rx_buf = heap_caps_calloc(s_rx_cap, sizeof(rmt_symbol_word_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!s_rx_buf) {
#if CONFIG_AMUSANT_IR_LEARN_LONG
        s_rx_cap = AMUSANT_IR_RX_MAX_WORDS;
#endif
        return AMUSANT_RESOURCE_LOW;
    }
    s_rx_done = false;
    s_rx_n = 0;
    amusant_status_t st = amusant_ir_ext_rx_open(&s_ext, &k_ext_port); /* closes channel and pin itself on failure */
    if (st != AMUSANT_OK) {
        heap_caps_free(s_rx_buf);
        s_rx_buf = NULL;
#if CONFIG_AMUSANT_IR_LEARN_LONG
        s_rx_cap = AMUSANT_IR_RX_MAX_WORDS;
#endif
    }
    return st;
}
#endif

#if CONFIG_AMUSANT_IR_RAW_DUMP
/* The dump's receive buffer (internal RAM, no DMA, AMUSANT_IR_DUMP_RX_WORDS symbols) plus a stash for one capture and one
 * chunk line (PSRAM: only read by the worker). Learn keeps its own, unchanged buffer. */
static amusant_status_t port_rx_open_dump(void *ctx)
{
    s_dump_words = heap_caps_calloc(AMUSANT_IR_DUMP_RX_WORDS, sizeof(uint32_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_dump_line = heap_caps_calloc(AMUSANT_IR_DUMP_LINE_MAX, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_dump_n = 0;
    if (!s_dump_words || !s_dump_line) {
        port_rx_close(ctx); /* frees what exists */
        return AMUSANT_RESOURCE_LOW;
    }
    s_rx_cap = AMUSANT_IR_DUMP_RX_WORDS; /* port_rx_close puts the learn size back */
    amusant_status_t st = port_rx_open(ctx); /* closes the channel by itself on failure */
    if (st != AMUSANT_OK) {
        port_rx_close(ctx); /* the stash and the capacity (the service does not close an open that failed) */
    }
    return st;
}
#if AMUSANT_IR_EXT_DUMP
/* Capture-only raw dump on the external receiver (G10): same PSRAM stash/line buffers and 512-symbol RX buffer, but opens
 * GPIO10 through port_rx_open_ext (no rail claim, no settle, no internal pull). */
static amusant_status_t port_rx_open_ext_dump(void *ctx)
{
    s_dump_words = heap_caps_calloc(AMUSANT_IR_DUMP_RX_WORDS, sizeof(uint32_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_dump_line = heap_caps_calloc(AMUSANT_IR_DUMP_LINE_MAX, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_dump_n = 0;
    if (!s_dump_words || !s_dump_line) {
        port_rx_close(ctx);
        return AMUSANT_RESOURCE_LOW;
    }
    s_rx_cap = AMUSANT_IR_DUMP_RX_WORDS; /* port_rx_close puts the learn size back */
    amusant_status_t st = port_rx_open_ext(ctx);
    if (st != AMUSANT_OK) {
        port_rx_close(ctx);
    }
    return st;
}
#endif

static bool port_dump_stash(void *ctx, const uint32_t *words, size_t n, uint32_t t_ms)
{
    (void)ctx;
    if (!s_dump_words || n == 0 || n > AMUSANT_IR_DUMP_RX_WORDS) {
        return false;
    }
    memcpy(s_dump_words, words, n * sizeof(uint32_t));
    s_dump_n = n;
    s_dump_t_ms = t_ms;
    return true;
}

static void dump_write(void *ctx, const char *line)
{
    (void)ctx;
    fputs(line, stdout); /* wired console only (amusant_ir_console.c checks the source before it submits) */
}

static void port_dump_emit(void *ctx, uint32_t seq)
{
    (void)ctx;
    if (s_dump_words && s_dump_line && s_dump_n) {
        amusant_ir_dump_emit(seq, s_dump_t_ms, s_dump_words, s_dump_n, s_dump_line, AMUSANT_IR_DUMP_LINE_MAX, dump_write, NULL);
        fflush(stdout);
    }
}
#endif

static amusant_status_t port_rx_arm(void *ctx)
{
    (void)ctx;
    s_rx_done = false;
    s_rx_n = 0;
    return map_rmt(rmt_receive(s_rx_ch, s_rx_buf, s_rx_cap * sizeof(rmt_symbol_word_t), &k_rx_cfg));
}

static amusant_status_t port_rx_take(void *ctx, const uint32_t **words, size_t *n)
{
    (void)ctx;
#if CONFIG_AMUSANT_IR_BENCH
    int probe = AMUSANT_IR_RX_GPIO; /* the pin of the receiver that is open */
#if CONFIG_AMUSANT_IR_EXT_RX
    if (amusant_ir_ext_rx_is_open(&s_ext)) {
        probe = AMUSANT_IR_EXT_RX_GPIO;
    }
#endif
    int lvl = gpio_get_level((gpio_num_t)probe); /* coarse activity count: level changes between polls */
    if (s_pin_last >= 0 && lvl != s_pin_last) {
        s_pin_toggles++;
    }
    s_pin_last = (int8_t)lvl;
#endif
    if (!s_rx_done) {
        return AMUSANT_PENDING;
    }
    size_t got = s_rx_n;
    *words = (const uint32_t *)s_rx_buf;
    *n = got > s_rx_cap ? s_rx_cap : got;
    return AMUSANT_OK;
}

#if AMUSANT_IR_SENDCAP
/* ---- send-and-capture (both Grove gates; amusant_ir_sendcap in amusant_ir.c, design 8.10) ----
 * The external receiver's open with the larger buffer: AMUSANT_IR_SENDCAP_RX_WORDS symbols (1600 bytes of internal RAM, freed by
 * port_rx_close, which also puts the learn size back). The pin handling is the receiver gate's (port_rx_open_ext). */
static amusant_status_t port_rx_open_cap(void *ctx)
{
    s_rx_cap = AMUSANT_IR_SENDCAP_RX_WORDS;
    amusant_status_t st = port_rx_open_ext(ctx);
    if (st != AMUSANT_OK) {
        s_rx_cap = AMUSANT_IR_RX_MAX_WORDS;
    }
    return st;
}
/* Waits for the armed capture to end (the receiver channel's 20 ms idle after the last mark), at most timeout_ms. */
static amusant_status_t port_rx_collect(void *ctx, uint32_t timeout_ms, const uint32_t **words, size_t *n)
{
    const int64_t until = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
    for (;;) {
        amusant_status_t st = port_rx_take(ctx, words, n);
        if (st != AMUSANT_PENDING) {
            return st;
        }
        if (esp_timer_get_time() >= until) {
            return AMUSANT_TIMEOUT;
        }
        vTaskDelay(1);
    }
}
static void port_tx_sampling(void *ctx, bool on)
{
    (void)ctx;
    amusant_ir_ext_tx_set_sampling(&s_xtx, on);
}
#endif

/* ------------------------------------------------------------ RMT TX */

static void port_tx_close(void *ctx)
{
    (void)ctx;
#if CONFIG_AMUSANT_IR_EXT_TX
    amusant_ir_ext_tx_close(&s_xtx, &k_xtx_port); /* GPIO9 back to output-low first, before the channel is disabled and deleted */
#endif
    if (s_tx_ch) {
        if (s_tx_enabled) {
            rmt_disable(s_tx_ch);
            s_tx_enabled = false;
        }
        rmt_del_channel(s_tx_ch); /* output disabled, pin released (rmt_tx.c) */
        s_tx_ch = NULL;
    }
    if (s_tx_enc) {
        rmt_del_encoder(s_tx_enc);
        s_tx_enc = NULL;
    }
    heap_caps_free(s_tx_buf);
    s_tx_buf = NULL;
}

static amusant_status_t port_tx_open(void *ctx)
{
#if CONFIG_AMUSANT_IR_EXT_TX
    if (s_rail_on_us && s_xtx.smp.begun) {
        /* the same settle, in slices of 10 ms with a vout5 sample after each, so the rail is measured from the moment it is on */
        amusant_ir_ext_tx_settle(&s_xtx, &k_xtx_port, s_rail_on_us + (int64_t)AMUSANT_IR_TX_SETTLE_MS * 1000);
    } else {
        s_xtx.send_active = true; /* sampling off (bench): still a send, so it still has a report line */
        wait_after_rail(AMUSANT_IR_TX_SETTLE_MS);
    }
#else
    wait_after_rail(AMUSANT_IR_TX_SETTLE_MS); /* boost up before the first mark (was the board's settle) */
#endif
    s_tx_buf = heap_caps_calloc(AMUSANT_IR_TX_MAX_WORDS, sizeof(rmt_symbol_word_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!s_tx_buf) {
        return AMUSANT_RESOURCE_LOW;
    }
    const rmt_tx_channel_config_t cfg = {
        .gpio_num = AMUSANT_IR_TX_GPIO,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = IR_RESOLUTION_HZ,
        .mem_block_symbols = IR_TX_MEM_SYMBOLS,
        .trans_queue_depth = 1,
        .flags = {.invert_out = false, .with_dma = false, .init_level = 0}, /* idle low: LED off */
    };
    esp_err_t e = rmt_new_tx_channel(&cfg, &s_tx_ch);
#if CONFIG_AMUSANT_IR_EXT_TX
    if (e == ESP_OK && amusant_ir_ext_tx_open(&s_xtx, &k_xtx_port) != AMUSANT_OK) {
        /* the read-back of the RMT signal failed or is not an RMT TX signal (or GPIO9 is not usable): nothing is sent */
        ESP_LOGW(TAG, "external emitter pin not connected: the send fails closed");
        e = ESP_FAIL;
    }
#endif
    if (e == ESP_OK) {
        const rmt_carrier_config_t car = {.frequency_hz = IR_CARRIER_HZ, .duty_cycle = IR_CARRIER_DUTY};
        e = rmt_apply_carrier(s_tx_ch, &car);
    }
    if (e == ESP_OK) {
        const rmt_copy_encoder_config_t enc = {}; /* empty struct in ESP-IDF v6.0.3 */
        e = rmt_new_copy_encoder(&enc, &s_tx_enc);
    }
    if (e == ESP_OK) {
        e = rmt_enable(s_tx_ch);
        s_tx_enabled = e == ESP_OK;
    }
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "TX open failed: %s", esp_err_to_name(e));
        port_tx_close(ctx);
    }
    return map_rmt(e);
}

static amusant_status_t port_tx_send(void *ctx, const uint32_t *words, size_t n, uint32_t timeout_ms)
{
    (void)ctx;
    if (n == 0 || n > AMUSANT_IR_TX_MAX_WORDS) {
        return AMUSANT_INVALID;
    }
    memcpy(s_tx_buf, words, n * sizeof(rmt_symbol_word_t));
    const rmt_transmit_config_t cfg = {.loop_count = 0, .flags = {.eot_level = 0}};
    esp_err_t e = rmt_transmit(s_tx_ch, s_tx_enc, s_tx_buf, n * sizeof(rmt_symbol_word_t), &cfg);
#if CONFIG_AMUSANT_IR_EXT_TX
    if (e != ESP_OK) {
        return map_rmt(e);
    }
    return amusant_ir_ext_tx_wait_done(&s_xtx, &k_xtx_port, timeout_ms); /* sliced waits with a vout5 sample after each */
#else
    if (e == ESP_OK) {
        e = rmt_tx_wait_all_done(s_tx_ch, (int)timeout_ms);
    }
    return map_rmt(e);
#endif
}

#if CONFIG_AMUSANT_IR_PRESETS || CONFIG_AMUSANT_IR_LEARN_LONG
/* ---- long frames (amusant_ir_long.h): one composite encoder = header copy encoder + bytes encoder + stop copy
 * encoder, so no symbol buffer is needed. Allocated internal RAM only for the send (the payload copy, 43 bytes, and
 * the composite, about 80 bytes), released on every path by amusant_long_tx_run_bytes. No DMA. */
typedef struct {
    rmt_encoder_t base;
    rmt_encoder_t *hdr, *bytes, *stop;
    uint32_t header_word;
    uint32_t stop_words[AMUSANT_LONG_STOP_WORDS_MAX];
    size_t n_stop;
    int state;
} long_encoder_t;
RMT_ENCODER_FUNC_ATTR
static size_t long_encode(rmt_encoder_t *encoder, rmt_channel_handle_t channel, const void *primary_data, size_t data_size,
                          rmt_encode_state_t *ret_state)
{
    long_encoder_t *e = __containerof(encoder, long_encoder_t, base);
    rmt_encode_state_t session = RMT_ENCODING_RESET;
    rmt_encode_state_t state = RMT_ENCODING_RESET;
    size_t n = 0;
    switch (e->state) {
    case 0: /* header */
        n += e->hdr->encode(e->hdr, channel, &e->header_word, sizeof(rmt_symbol_word_t), &session);
        if (session & RMT_ENCODING_COMPLETE) {
            e->state = 1;
        }
        if (session & RMT_ENCODING_MEM_FULL) {
            state |= RMT_ENCODING_MEM_FULL;
            goto out;
        }
    /* fall through */
    case 1: /* payload bits */
        n += e->bytes->encode(e->bytes, channel, primary_data, data_size, &session);
        if (session & RMT_ENCODING_COMPLETE) {
            e->state = 2;
        }
        if (session & RMT_ENCODING_MEM_FULL) {
            state |= RMT_ENCODING_MEM_FULL;
            goto out;
        }
    /* fall through */
    case 2: /* stop mark and gap */
        n += e->stop->encode(e->stop, channel, e->stop_words, e->n_stop * sizeof(rmt_symbol_word_t), &session);
        if (session & RMT_ENCODING_COMPLETE) {
            e->state = RMT_ENCODING_RESET;
            state |= RMT_ENCODING_COMPLETE;
        }
        if (session & RMT_ENCODING_MEM_FULL) {
            state |= RMT_ENCODING_MEM_FULL;
        }
    }
out:
    *ret_state = state;
    return n;
}
static esp_err_t long_del(rmt_encoder_t *encoder)
{
    long_encoder_t *e = __containerof(encoder, long_encoder_t, base);
    rmt_del_encoder(e->hdr);
    rmt_del_encoder(e->bytes);
    rmt_del_encoder(e->stop);
    heap_caps_free(e);
    return ESP_OK;
}
RMT_ENCODER_FUNC_ATTR
static esp_err_t long_reset(rmt_encoder_t *encoder)
{
    long_encoder_t *e = __containerof(encoder, long_encoder_t, base);
    rmt_encoder_reset(e->hdr);
    rmt_encoder_reset(e->bytes);
    rmt_encoder_reset(e->stop);
    e->state = RMT_ENCODING_RESET;
    return ESP_OK;
}
static amusant_status_t lo_set_carrier(void *c, uint32_t hz, uint8_t duty_pct)
{
    (void)c;
    const rmt_carrier_config_t car = {.frequency_hz = hz, .duty_cycle = (float)duty_pct / 100.0f};
    return map_rmt(rmt_apply_carrier(s_tx_ch, &car));
}
static void *lo_alloc(void *c, size_t n)
{
    (void)c;
    return heap_caps_calloc(1, n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}
static void lo_release(void *c, void *p)
{
    (void)c;
    heap_caps_free(p);
}
static amusant_status_t lo_new_copy(void *c, void **enc)
{
    (void)c;
    const rmt_copy_encoder_config_t cfg = {};
    return map_rmt(rmt_new_copy_encoder(&cfg, (rmt_encoder_handle_t *)enc));
}
static amusant_status_t lo_new_bytes(void *c, uint32_t bit0, uint32_t bit1, void **enc)
{
    (void)c;
    rmt_bytes_encoder_config_t cfg = {.flags = {.msb_first = 0}}; /* LSB first */
    memcpy(&cfg.bit0, &bit0, sizeof(bit0));
    memcpy(&cfg.bit1, &bit1, sizeof(bit1));
    return map_rmt(rmt_new_bytes_encoder(&cfg, (rmt_encoder_handle_t *)enc));
}
static amusant_status_t lo_new_composite(void *c, amusant_long_plan_t *plan, void **enc)
{
    (void)c;
    long_encoder_t *e = heap_caps_calloc(1, sizeof(*e), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!e) {
        return AMUSANT_RESOURCE_LOW;
    }
    e->base.encode = long_encode;
    e->base.del = long_del;
    e->base.reset = long_reset;
    e->hdr = plan->hdr_enc;
    e->bytes = plan->bytes_enc;
    e->stop = plan->stop_enc;
    e->header_word = plan->header_word;
    memcpy(e->stop_words, plan->stop_words, sizeof(e->stop_words));
    e->n_stop = plan->n_stop;
    *enc = &e->base; /* the composite now owns the three sub-encoders */
    return AMUSANT_OK;
}
static amusant_status_t lo_transmit(void *c, void *enc, const uint8_t *payload, size_t len)
{
    (void)c;
    const rmt_transmit_config_t cfg = {.loop_count = 0, .flags = {.eot_level = 0}};
    return map_rmt(rmt_transmit(s_tx_ch, (rmt_encoder_handle_t)enc, payload, len, &cfg));
}
static amusant_status_t lo_wait(void *c, uint32_t timeout_ms)
{
    (void)c;
#if CONFIG_AMUSANT_IR_EXT_TX
    return amusant_ir_ext_tx_wait_done(&s_xtx, &k_xtx_port, timeout_ms); /* the same sliced, sampled wait as the NEC path */
#else
    return map_rmt(rmt_tx_wait_all_done(s_tx_ch, (int)timeout_ms));
#endif
}
static void lo_stop(void *c)
{
    (void)c;
    if (s_tx_ch && s_tx_enabled) {
        rmt_disable(s_tx_ch); /* stops the transmission before its payload copy is freed; port_tx_close deletes the channel */
        s_tx_enabled = false;
    }
}
static void lo_del_encoder(void *c, void *enc)
{
    (void)c;
    rmt_del_encoder((rmt_encoder_handle_t)enc);
}
static const amusant_long_tx_ops_t k_long_ops = {
    .set_carrier = lo_set_carrier,
    .alloc = lo_alloc,
    .release = lo_release,
    .new_copy = lo_new_copy,
    .new_bytes = lo_new_bytes,
    .new_composite = lo_new_composite,
    .transmit = lo_transmit,
    .wait = lo_wait,
    .stop = lo_stop,
    .del_encoder = lo_del_encoder,
};
#if CONFIG_AMUSANT_IR_PRESETS
static amusant_status_t port_tx_send_long(void *ctx, uint16_t ref, uint32_t timeout_ms)
{
    (void)ctx;
    return amusant_long_tx_run(&k_long_ops, ref, timeout_ms);
}
/* Pure table lookup (no hardware): amusant_ir_send refuses an unknown reference before any lease or rail claim. */
static bool port_tx_long_known(void *ctx, uint16_t ref)
{
    (void)ctx;
    return amusant_long_find(ref) != NULL;
}
#endif
#if CONFIG_AMUSANT_IR_LEARN_LONG
static amusant_status_t port_tx_send_long_bytes(void *ctx, uint8_t proto, const uint8_t *bytes, size_t len, uint32_t timeout_ms)
{
    (void)ctx;
    return amusant_long_tx_run_bytes(&k_long_ops, proto, bytes, len, timeout_ms);
}
static bool port_long_slot_load(void *ctx, uint8_t proto, uint8_t slot_id, amusant_learnlong_frame_t *out)
{
    (void)ctx;
    return amusant_store_esp_load_long_slot(proto, slot_id, out);
}
#endif
#endif
static uint32_t port_now(void *ctx)
{
    (void)ctx;
    return amusant_ir_esp_now_ms();
}

static const amusant_ir_port_t k_port = {
    .rail_claim = port_rail_claim,
    .rail_release = port_rail_release,
    .audio_excl_begin = port_audio_begin,
    .audio_excl_end = port_audio_end,
    .audio_preempted = port_audio_preempted,
    .rx_open = port_rx_open,
    .rx_arm = port_rx_arm,
    .rx_take = port_rx_take,
    .rx_close = port_rx_close,
    .tx_open = port_tx_open,
    .tx_send = port_tx_send,
    .tx_close = port_tx_close,
#if CONFIG_AMUSANT_IR_PRESETS
    .tx_send_long = port_tx_send_long,
    .tx_long_known = port_tx_long_known,
#endif
#if CONFIG_AMUSANT_IR_EXT_RX
    .rx_open_ext = port_rx_open_ext,
#endif
#if CONFIG_AMUSANT_IR_LEARN_LONG
    .tx_send_long_bytes = port_tx_send_long_bytes,
    .long_slot_load = port_long_slot_load,
#endif
#if AMUSANT_IR_SENDCAP
    .rx_open_cap = port_rx_open_cap,
    .rx_collect = port_rx_collect,
    .tx_sampling = port_tx_sampling,
#endif
    .now_ms = port_now,
    .ctx = NULL,
#if CONFIG_AMUSANT_IR_BENCH
    .rx_diag = amusant_ir_bench_rx_diag,       /* wired console only (amusant_ir_console.c) */
    .rx_summary = amusant_ir_bench_rx_summary, /* one line per learn, any source (Tools UI included) */
#endif
};
#if CONFIG_AMUSANT_IR_RAW_DUMP
/* Wired bench word only: the broker admits AMUSANT_SRC_BENCH alone for the dump action. */
static const amusant_ir_dump_port_t k_dump_port = {
    .rx_open_dump = port_rx_open_dump,
#if AMUSANT_IR_EXT_DUMP
    .rx_open_ext_dump = port_rx_open_ext_dump,
#endif
    .dump_stash = port_dump_stash,
    .dump_emit = port_dump_emit,
};
#endif

/* ------------------------------------------------------------ records */

/* The broker's resolver is the shared table (amusant_records.h): each resolver owns its own IDs ("bench",
 * "preview", "ir<N>"); the first answer other than NOT_FOUND wins. Lookups use a copy of the table taken under
 * the table lock, so a function is never paired with another registration's context. */
bool amusant_ir_esp_set_records(amusant_record_port_t records)
{
    return amusant_records_add(&s_records, records);
}

/* ------------------------------------------------------------ state + worker */

static bool init_once(void)
{
    portENTER_CRITICAL(&s_init_mux);
    int st = s_init;
    if (st == 0) {
        s_init = 1;
    }
    portEXIT_CRITICAL(&s_init_mux);
    if (st == 2) {
        return true;
    }
    if (st == 1) {
        for (int i = 0; i < 100 && s_init == 1; i++) {
            vTaskDelay(1);
        }
        return s_init == 2;
    }
    if (st == -1) {
        return false;
    }
    ir_state_t *p = heap_caps_calloc(1, sizeof(*p), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) {
        ESP_LOGE(TAG, "no PSRAM for the IR state (%u B)", (unsigned)sizeof(*p));
        s_init = 0; /* may try again later */
        return false;
    }
    s_lease_lock = xSemaphoreCreateMutexStatic(&s_lease_lock_buf);
    s_broker_lock = xSemaphoreCreateMutexStatic(&s_broker_lock_buf);
    s_worker_lock = xSemaphoreCreateMutexStatic(&s_worker_lock_buf);
    amusant_lease_init(&p->leases, (amusant_lock_port_t){mtx_lock, mtx_unlock, s_lease_lock});
    const amusant_ir_policy_t policy = {.enabled = true, .rail_allowed = IR_RAIL_ALLOWED, .rx_mark_level = false};
    amusant_ir_init(&p->ir, &k_port, &p->leases, policy);
#if CONFIG_AMUSANT_IR_RAW_DUMP
    amusant_ir_set_dump_port(&p->ir, &k_dump_port);
#endif
    const amusant_broker_policy_t bpol = {.remote_enabled = false}; /* off at every boot (amusant_ir_esp_set_remote) */
    amusant_broker_init(&p->broker, (amusant_lock_port_t){mtx_lock, mtx_unlock, s_broker_lock}, &p->ir,
                        (amusant_record_port_t){amusant_records_resolve, &s_records}, bpol);
    s_st = p;
    s_init = 2;
    return true;
}

static void worker(void *arg)
{
    (void)arg;
    for (;;) {
        uint32_t wait = 0;
        if (amusant_broker_step(&s_st->broker, &wait)) {
            if (wait) {
                ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(wait));
            }
            continue;
        }
        if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(AMUSANT_IR_WORKER_IDLE_MS)) > 0) {
            continue;
        }
        /* Idle: exit, unless a submit got in (it holds the worker lock while queueing). */
        if (xSemaphoreTake(s_worker_lock, pdMS_TO_TICKS(LOCK_WAIT_MS)) != pdTRUE) {
            continue;
        }
        if (!amusant_broker_busy(&s_st->broker)) {
            s_worker = NULL;
            xSemaphoreGive(s_worker_lock);
            vTaskDeleteWithCaps(NULL);
            return;
        }
        xSemaphoreGive(s_worker_lock);
    }
}

amusant_status_t amusant_ir_esp_submit(const amusant_request_t *req)
{
    if (!init_once()) {
        return AMUSANT_RESOURCE_LOW;
    }
    if (xSemaphoreTake(s_worker_lock, pdMS_TO_TICKS(LOCK_WAIT_MS)) != pdTRUE) {
        return AMUSANT_BUSY;
    }
    if (!s_worker) {
        /* Stack and TCB in PSRAM: the internal (DMA-capable) heap is the scarce one. */
        if (xTaskCreatePinnedToCoreWithCaps(worker, "amusant_ir", AMUSANT_IR_WORKER_STACK, NULL, WORKER_PRIORITY,
                                            &s_worker, tskNO_AFFINITY, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
            s_worker = NULL;
            xSemaphoreGive(s_worker_lock);
            return AMUSANT_RESOURCE_LOW;
        }
    }
    amusant_status_t st = amusant_broker_submit(&s_st->broker, req);
    if (st == AMUSANT_PENDING) {
        xTaskNotifyGive(s_worker);
    }
    xSemaphoreGive(s_worker_lock);
    return st;
}

amusant_status_t amusant_ir_esp_cancel(uint32_t request_id)
{
    if (s_init != 2) {
        return AMUSANT_NOT_FOUND;
    }
    amusant_status_t st = amusant_broker_cancel(&s_st->broker, request_id);
    if (st == AMUSANT_OK && xSemaphoreTake(s_worker_lock, pdMS_TO_TICKS(LOCK_WAIT_MS)) == pdTRUE) {
        if (s_worker) {
            xTaskNotifyGive(s_worker);
        }
        xSemaphoreGive(s_worker_lock);
    }
    return st;
}

bool amusant_ir_esp_set_remote(bool enabled)
{
    if (!init_once()) {
        return false;
    }
    amusant_broker_set_remote(&s_st->broker, enabled);
    return true;
}

bool amusant_ir_esp_session_changed(uint32_t session_gen)
{
    if (!init_once()) {
        return false;
    }
    amusant_broker_session_changed(&s_st->broker, session_gen);
    return true;
}

uint32_t amusant_ir_esp_leases(void)
{
    return s_init == 2 ? amusant_lease_held(&s_st->leases) : 0;
}

void amusant_ir_esp_status(amusant_ir_esp_status_t *out)
{
    memset(out, 0, sizeof(*out));
    out->policy = (amusant_ir_policy_t){.enabled = true, .rail_allowed = IR_RAIL_ALLOWED, .rx_mark_level = false};
    if (s_init != 2) {
        return;
    }
    out->initialized = true;
    out->worker_running = s_worker != NULL;
    out->state = amusant_ir_state(&s_st->ir);
    out->ir = s_st->ir.stats;
    out->broker = s_st->broker.stats;
    out->leases = amusant_lease_held(&s_st->leases);
    out->queued = s_st->broker.count;
}

#if CONFIG_AMUSANT_IR_BENCH
void amusant_ir_esp_rx_pins(int *at_open, int *at_close)
{
    *at_open = s_pin_open;
    *at_close = s_pin_close;
}

#if CONFIG_AMUSANT_IR_EXT_RX
void amusant_ir_esp_ext_levels(int *at_open, int *at_close)
{
    *at_open = s_ext_open_lvl;
    *at_close = s_ext_close_lvl;
}
#endif

void amusant_ir_esp_rx_info(amusant_ir_esp_rx_info_t *out)
{
    out->pin_open = s_pin_open;
    out->pin_close = s_pin_close;
    out->pin_pre = s_pin_pre;
    memcpy(out->pin_ms, s_pin_ms, sizeof(out->pin_ms));
    out->pwr_src_pre = s_pmic_pre.pwr_src;
    out->cfg_open = s_pmic_open.pwr_cfg;
    out->src_open = s_pmic_open.pwr_src;
    out->cfg_close = s_pmic_close.pwr_cfg;
    out->rmt_syms = (uint32_t)s_rmt_syms;
    out->pin_toggles = (uint32_t)s_pin_toggles;
    out->pull_up = s_pull_up_on;
    out->settle_ms = s_settle_ms;
    out->settle_discards = s_settle_discards;
    out->settle_syms = s_settle_syms;
    out->settle_edges = s_settle_edges;
    out->pad_pre = s_pad_pre;
    out->pad_rx = s_pad_rx;
    out->pmic_pre = s_pmic_pre;
    out->pmic_open = s_pmic_open;
    out->pmic_close = s_pmic_close;
}
#endif

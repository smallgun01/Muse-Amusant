/*
 * Amusant v2 (Jellii Unleashed): ESP-IDF binding of the IR service and the
 * action broker (CONFIG_AMUSANT_IR). Callers (bench console now, the Tools UI
 * in task 5, the Link adapter in task 6) use only these functions.
 *
 * Nothing runs at boot. The first submit allocates the broker, IR service
 * and lease state in PSRAM and starts one worker task (stack in PSRAM); the
 * worker exits after AMUSANT_IR_WORKER_IDLE_MS without work. RMT channels,
 * their buffers, the EXT_5V claim and the amp exclusion exist only during a
 * learn or send (docs/v2/ir-service.md sections 3 and 7).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "amusant_board.h"
#include "amusant_broker.h"
#include "amusant_records.h"
#include "amusant_ir.h"
#if CONFIG_AMUSANT_IR_EXT_TX
#include "amusant_ir_ext_tx.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define AMUSANT_IR_TX_GPIO 46 /* vendor IR example, M5Stack StickS3 pin map */
#define AMUSANT_IR_RX_GPIO 42
#define AMUSANT_IR_WORKER_IDLE_MS 2000u
#if CONFIG_AMUSANT_IR_EXT_TX
#define AMUSANT_IR_WORKER_STACK 6144u /* the send path also samples vout5 through the board's I2C driver, and a send-and-capture compares */
#else
#define AMUSANT_IR_WORKER_STACK 4096u
#endif
/* Power-up wait after EXT_5V switches on (the board's claim no longer waits). RX: the references keep the rail on
 * long before receiving (M5Unified's begin() switches it on by default, Bruce at IR menu entry), the VSOP38338
 * datasheet gives no power-up time, so the receiver gets 500 ms with the RMT channel already listening; every capture
 * in that window is discarded (counted as the noise baseline) and the channel is re-armed afterwards. TX: the LED
 * only needs the boost up; unchanged from the earlier board settle. */
#define AMUSANT_IR_RX_SETTLE_MS 500u
#define AMUSANT_IR_TX_SETTLE_MS 50u

/* Monotonic milliseconds (esp_timer), for request deadlines. */
uint32_t amusant_ir_esp_now_ms(void);

/* amusant_broker_submit() on the shared broker, then makes sure the worker
 * runs. AMUSANT_RESOURCE_LOW if the state or the worker cannot be allocated. */
amusant_status_t amusant_ir_esp_submit(const amusant_request_t *req);

amusant_status_t amusant_ir_esp_cancel(uint32_t request_id);

/* Muse commands (task 6): the broker's remote opt-in and session generation.
 * Both allocate the shared state on first use. false: it could not. */
bool amusant_ir_esp_set_remote(bool enabled);
bool amusant_ir_esp_session_changed(uint32_t session_gen);

/* Registers a record resolver (idempotent; at most AMUSANT_IR_RECORD_PORTS:
 * the bench's "bench", the Tools preview "preview", the store's "ir<N>").
 * Each resolver answers NOT_FOUND for IDs it does not own. Default: every ID
 * is NOT_FOUND. false: no free slot. */
#define AMUSANT_IR_RECORD_PORTS AMUSANT_RECORD_PORTS /* amusant_records.h */
bool amusant_ir_esp_set_records(amusant_record_port_t records);

/* Held lease bits for the diagnostic snapshot; 0 before first use. */
uint32_t amusant_ir_esp_leases(void);

typedef struct {
    bool initialized;
    bool worker_running;
    amusant_ir_state_t state;
    amusant_ir_policy_t policy;
    amusant_ir_stats_t ir;
    amusant_broker_stats_t broker;
    uint32_t leases;
    uint8_t queued;
} amusant_ir_esp_status_t;

void amusant_ir_esp_status(amusant_ir_esp_status_t *out);

/* Bench diagnostic (CONFIG_AMUSANT_IR_BENCH only): GPIO42 level read right after the last RX open
 * (rail settled, receiver idle) and just before its close; -1 = not sampled. */
void amusant_ir_esp_rx_pins(int *at_open, int *at_close);
#if CONFIG_AMUSANT_IR_EXT_RX
/* Bench diagnostic of the external receiver's learn: GPIO10 level right after the channel was armed (the module's S1 idles
 * high) and just before it was closed; -1 = not sampled. */
void amusant_ir_esp_ext_levels(int *at_open, int *at_close);
#endif
#if CONFIG_AMUSANT_IR_EXT_TX
/* The last measured send's vout5 sampling report (amusant_ir_ext_tx.h): zeroed (valid = false) before the first one. For the
 * wired status line only; never in a Muse reply. */
void amusant_ir_esp_tx_last(amusant_tx_report_t *out);
#endif
#define AMUSANT_IR_PIN_SAMPLES 6u /* GPIO42 after rail on at 1, 10, 50, 100, 200, 500 ms */
typedef struct {
    int8_t pu, pd, ie, fun; /* gpio_get_io_config() of GPIO42; fun = IO_MUX function; -1 = not read */
} amusant_ir_esp_pad_t;
typedef struct {
    int pin_open, pin_close;  /* GPIO42 levels (as above); -1 = not sampled */
    int pin_pre;              /* GPIO42 just before the rail claim (input enabled first); -1 = not sampled */
    int8_t pin_ms[AMUSANT_IR_PIN_SAMPLES]; /* GPIO42 at AMUSANT_IR_PIN_SAMPLE_MS after rail on; -1 = not sampled */
    int pwr_src_pre;          /* PMIC 0x04 before the EXT_5V claim (boost off); -1 = not read */
    int cfg_open, src_open;   /* PMIC 0x06 / 0x04 right after the RX open (rail on); -1 = not read */
    int cfg_close;            /* PMIC 0x06 just before the RX close; -1 = not read */
    uint32_t rmt_syms;        /* RMT symbols delivered this learn (settle included) */
    uint32_t pin_toggles;     /* GPIO42 level changes seen by the worker's polls (coarse activity) */
    bool pull_up;             /* the internal pull-up on GPIO42 was applied this learn */
    uint32_t settle_ms;       /* measured rail-on to RX-armed time */
    uint32_t settle_discards; /* RMT captures discarded during the settle */
    uint32_t settle_syms, settle_edges; /* their symbols and level edges: the no-remote noise baseline */
    amusant_ir_esp_pad_t pad_pre, pad_rx; /* GPIO42 pad before the channel and after the pull-up + rmt_enable */
    amusant_board_pmic_snap_t pmic_pre, pmic_open, pmic_close; /* before the claim, after the settle, before close */
} amusant_ir_esp_rx_info_t;
/* Bench diagnostic for the per-learn summary (CONFIG_AMUSANT_IR_BENCH only). Read-only PMIC peeks under the board lock. */
void amusant_ir_esp_rx_info(amusant_ir_esp_rx_info_t *out);

#ifdef __cplusplus
}
#endif

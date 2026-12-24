/*
 * Amusant v2 (Jellii Unleashed): StickS3 board seam for the IR service
 * (G1 task 4, CONFIG_AMUSANT_IR).
 *
 * Declared here, implemented by the board owner in
 * esp32/components/muse/boards/board_m5stack_sticks3.c (seam patch
 * patches/v2/0002-amusant-board-pmic-lock-ir-seam.patch). Amusant never
 * touches PMIC registers itself (ADR-6). With CONFIG_AMUSANT_IR the board
 * serializes every PMIC read-modify-write under one board-owned mutex,
 * because register 0x06 holds charge enable, the 3.3 V DCDC enable, the 5 V
 * boost (EXT_5V) and the LED bits together, and register 0x11 holds the
 * speaker amp enable and the LCD/audio power.
 *
 * EXT_5V powers IR TX and RX, the Grove port and the Hat EXT_5V pin (M5Stack
 * StickS3 docs, "EXT_5V_EN"). While it is an output, nothing may supply 5 V
 * through Grove or Hat EXT_5V. The claim refuses to switch it on when the
 * PMIC reports a source on 5VINOUT (PWR_SRC 0x04 bit 1, read while the boost
 * is off; M5Unified M5PM1_Class.hpp) and when the boost is already on under
 * another owner.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Reference-counted EXT_5V claim. The first claim checks the topology, sets
 * PWR_CFG bit 3 (the same read-modify-write as M5Unified's
 * M5PM1_Class::setExtOutput(true), the only register M5Unified writes for the
 * StickS3 external output) and reads it back. It returns without a settle
 * delay: the caller waits for its own load (the IR binding: amusant_ir_esp.h).
 * ESP_OK; ESP_ERR_NOT_ALLOWED: external 5 V present on 5VINOUT;
 * ESP_ERR_INVALID_STATE: boost already on under another owner, a latched
 * fault, or the count is full; ESP_ERR_TIMEOUT: PMIC lock; other: I2C.
 * On a failed enable the board tries to switch the boost off again and
 * latches a fault (no further claims until reboot) if that fails too.
 */
esp_err_t amusant_board_rail_claim(void);

/* Drops one claim; the last one switches the boost off and is dropped only once that succeeded. A failed
 * switch-off (I2C error) or a PMIC lock timeout KEEPS the claim, because the rail may still be on, and latches the
 * fault (no new claim until reboot). The caller retries the release; the retry that succeeds drops the claim and
 * clears bit 3. ESP_ERR_INVALID_STATE without a claim (nothing to retry); ESP_ERR_TIMEOUT: PMIC lock; other: I2C. */
esp_err_t amusant_board_rail_release(void);

/*
 * Speaker-amp exclusion for IR RX (the vendor requires the amp off while
 * receiving). Refused (ESP_ERR_INVALID_STATE) while the speaker was written
 * in the last AMUSANT_BOARD_AMP_QUIET_MS or another exclusion is active.
 * While excluded the amp pin is held low; the codec's own on/off requests
 * still update its desired state. Speaker audio or the codec switching the
 * amp on ends the exclusion at once (audio wins) and increments the epoch.
 */
esp_err_t amusant_board_amp_exclusion_begin(uint32_t *epoch);
#define AMUSANT_BOARD_AMP_QUIET_MS 1500

/* Ends the exclusion and restores the codec's desired amp state (not a
 * snapshot from before the exclusion). If the PMIC cannot be written, the
 * exclusion stays marked and the next speaker write restores the amp. */
void amusant_board_amp_exclusion_end(void);

/* True if audio ended the exclusion that returned `epoch`. */
bool amusant_board_amp_preempted(uint32_t epoch);

/* Called by muse_audio_write_chained() (seam in muse_audio.c) for every
 * speaker write. Cheap when no exclusion is active. */
void amusant_board_speaker_activity(void);

typedef struct {
    uint8_t rail_claims;
    bool rail_fault;
    bool amp_want;     /* the codec's desired amp state */
    bool amp_excluded;
    uint32_t amp_preempts;
} amusant_board_state_t;

/* Snapshot of the seam's state (no PMIC access). */
void amusant_board_state(amusant_board_state_t *out);

/* Raw M5PM1 registers on the EXT_5V / IR path; -1 = not read. */
typedef struct {
    int16_t pwr_src;    /* 0x04 PWR_SRC: bit 1 a source on 5VINOUT (valid while the boost is off) */
    int16_t pwr_cfg;    /* 0x06 PWR_CFG: bit 3 the 5 V boost (EXT_5V) */
    int16_t i2c_cfg;    /* 0x09 I2C_CFG: idle-sleep setting (M5Unified's begin() writes 0) */
    int16_t gpio_mode;  /* 0x10 PM1 GPIO direction (1 = output) */
    int16_t gpio_out;   /* 0x11 PM1 GPIO output latch (bit 2 LCD/audio power, bit 3 amp) */
    int16_t gpio_drv;   /* 0x13 PM1 GPIO drive (1 = open drain) */
    int16_t gpio_func0; /* 0x16 PM1 GPIO0-3 function, 2 bits per pin */
    int32_t vin_mv;     /* 0x24 USB/VIN, mV */
    int32_t vout5_mv;   /* 0x26 5VOUT ADC: the EXT_5V (GROVE_5V) rail that feeds the IR receiver, mV */
} amusant_board_pmic_snap_t;

/* Read-only snapshot of those registers under the board lock (ADR-6), for the wired
 * bench diagnostic only; no write. ESP_ERR_TIMEOUT: PMIC lock; other: I2C (fields
 * after the failed read stay -1). */
esp_err_t amusant_board_pmic_snapshot(amusant_board_pmic_snap_t *out);
#if CONFIG_AMUSANT_IR_EXT_TX
/* Send-time sampler read (CONFIG_AMUSANT_IR_EXT_TX, task 21, design 8.5): the 5VOUT ADC register pair (0x26, 16 bit little
 * endian, mV) and nothing else, under the board lock, waiting at most lock_wait_ms for it. Read only: no write, no
 * read-modify-write. *mv is -1 unless ESP_OK. ESP_ERR_TIMEOUT: the lock was not free in time; other: I2C. The caller counts a
 * failure as a missing sample, not as a failed send. */
esp_err_t amusant_board_vout5_sample(uint32_t lock_wait_ms, int32_t *mv);
#endif

#ifdef __cplusplus
}
#endif

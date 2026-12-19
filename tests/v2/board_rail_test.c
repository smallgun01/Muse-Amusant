/*
 * Amusant v2: host test of the StickS3 board seam's EXT_5V claim/release (seam 0002).
 *
 * The code under test is the real one: tests/v2/run_host_c_tests.py cuts the added lines of seam 0002 for
 * board_m5stack_sticks3.c out of the patch (board_seam.inc) and this file includes them. Only the layer below is
 * faked: the PMIC lock, the I2C register reads and the read-modify-write (pmic_read / pmic_update_raw), with
 * failure injection. So this proves the claim bookkeeping (refcount, fault latch, order of checks); it does not
 * prove the I2C driver or the pin electrics.
 *
 * Round 1 R1-1: a failed EXT_5V release keeps the claim (the rail may still be on), latches the fault, and a retry
 * that succeeds clears the claim and bit 3 without a second switch-off.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "esp_err.h"

static int g_failures, g_checks;
#define CHECK(cond)                                                              \
    do {                                                                         \
        g_checks++;                                                              \
        if (!(cond)) {                                                           \
            g_failures++;                                                        \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);               \
        }                                                                        \
    } while (0)

/* ---- the fake PMIC and lock under the seam code ---- */
#define PMIC_PWR_SRC 0x04
#define PMIC_SRC_5VINOUT 0x02
#define PMIC_PWR_CFG 0x06
#define PMIC_PWR_5V_OUT 0x08
#define PMIC_GPIO_OUT 0x11
#define PMIC_SPK 0x08

static uint8_t g_reg[256];
static int g_fail_updates;   /* the next N pmic_update_raw calls fail with ESP_FAIL and change nothing */
static int g_fail_reads;     /* the next N pmic_read calls fail */
static int g_fail_locks;     /* the next N pmic_lock calls time out */
static bool g_stuck_off;     /* an "on" update reports success but the bit does not stick */
static int g_off_writes;     /* successful switch-offs of bit 3 */
static int g_on_writes;      /* successful switch-ons of bit 3 */
static bool g_locked;
static int g_locks, g_unlocks;

static bool pmic_lock(void)
{
    if (g_fail_locks > 0) {
        g_fail_locks--;
        return false;
    }
    CHECK(!g_locked); /* the board lock is not recursive */
    g_locked = true;
    g_locks++;
    return true;
}
static void pmic_unlock(void)
{
    CHECK(g_locked);
    g_locked = false;
    g_unlocks++;
}
static esp_err_t pmic_read(uint8_t reg, uint8_t *buf, size_t len)
{
    CHECK(g_locked); /* every PMIC access of the seam is under the board lock (ADR-6) */
    if (g_fail_reads > 0) {
        g_fail_reads--;
        return ESP_FAIL;
    }
    for (size_t i = 0; i < len; i++) {
        buf[i] = g_reg[(reg + i) & 0xFF];
    }
    return ESP_OK;
}
static esp_err_t pmic_update_raw(uint8_t reg, uint8_t mask, bool on)
{
    CHECK(g_locked);
    if (g_fail_updates > 0) {
        g_fail_updates--;
        return ESP_FAIL;
    }
    if (reg == PMIC_PWR_CFG && (mask & PMIC_PWR_5V_OUT)) {
        if (on && !g_stuck_off) {
            g_reg[reg] |= mask;
            g_on_writes++;
        } else if (!on) {
            g_reg[reg] &= (uint8_t)~mask;
            g_off_writes++;
        }
        return ESP_OK;
    }
    g_reg[reg] = on ? (uint8_t)(g_reg[reg] | mask) : (uint8_t)(g_reg[reg] & ~mask);
    return ESP_OK;
}
static int64_t g_now_us = 5000000;
static int64_t esp_timer_get_time(void)
{
    return g_now_us;
}

#include "amusant_board.h"

#pragma GCC diagnostic ignored "-Wunused-function"
#include "board_seam.inc"

static bool rail_bit(void)
{
    return (g_reg[PMIC_PWR_CFG] & PMIC_PWR_5V_OUT) != 0;
}

static void reset(void)
{
    memset(g_reg, 0, sizeof(g_reg));
    g_fail_updates = g_fail_reads = g_fail_locks = 0;
    g_stuck_off = false;
    g_off_writes = g_on_writes = 0;
    s_rail_claims = 0; /* the seam's own state: same translation unit */
    s_rail_fault = false;
}

static amusant_board_state_t state(void)
{
    amusant_board_state_t s;
    amusant_board_state(&s);
    return s;
}

static void test_claim_release_and_refcount(void)
{
    reset();
    CHECK(amusant_board_rail_claim() == ESP_OK && rail_bit() && state().rail_claims == 1 && g_on_writes == 1);
    CHECK(amusant_board_rail_claim() == ESP_OK && state().rail_claims == 2 && g_on_writes == 1); /* no second write */
    CHECK(amusant_board_rail_release() == ESP_OK && state().rail_claims == 1 && rail_bit() && g_off_writes == 0);
    CHECK(amusant_board_rail_release() == ESP_OK && state().rail_claims == 0 && !rail_bit() && g_off_writes == 1);
    CHECK(!state().rail_fault);
    CHECK(amusant_board_rail_release() == ESP_ERR_INVALID_STATE && g_off_writes == 1); /* nothing to release */
    CHECK(g_locks == g_unlocks);
}

static void test_claim_refusals(void)
{
    reset();
    g_reg[PMIC_PWR_SRC] = PMIC_SRC_5VINOUT; /* external 5 V on Grove/Hat */
    CHECK(amusant_board_rail_claim() == ESP_ERR_NOT_ALLOWED && !rail_bit() && state().rail_claims == 0);
    reset();
    g_reg[PMIC_PWR_CFG] = PMIC_PWR_5V_OUT; /* on, not by us */
    CHECK(amusant_board_rail_claim() == ESP_ERR_INVALID_STATE && state().rail_claims == 0 && g_off_writes == 0);
    reset();
    g_stuck_off = true; /* read-back says off: switched off again, no fault, no claim */
    CHECK(amusant_board_rail_claim() == ESP_ERR_INVALID_RESPONSE && state().rail_claims == 0 && !state().rail_fault);
    reset();
    g_fail_locks = 1;
    CHECK(amusant_board_rail_claim() == ESP_ERR_TIMEOUT && state().rail_claims == 0 && !rail_bit());
    CHECK(g_locks == g_unlocks && !g_locked);
}

/* R1-1: I2C failure on the last release. */
static void test_release_failure_keeps_claim_latches_fault_and_retries(void)
{
    reset();
    CHECK(amusant_board_rail_claim() == ESP_OK && rail_bit());
    g_fail_updates = 1;
    CHECK(amusant_board_rail_release() == ESP_FAIL);
    CHECK(state().rail_claims == 1 && rail_bit()); /* the claim is kept: the rail may still be on */
    CHECK(state().rail_fault);                      /* latched at once */
    CHECK(amusant_board_rail_claim() == ESP_ERR_INVALID_STATE && state().rail_claims == 1); /* no new claim */
    /* the retry succeeds: claim cleared, bit 3 off, exactly one successful switch-off */
    CHECK(amusant_board_rail_release() == ESP_OK);
    CHECK(state().rail_claims == 0 && !rail_bit() && g_off_writes == 1);
    CHECK(state().rail_fault); /* stays latched until reboot, as designed */
    CHECK(amusant_board_rail_release() == ESP_ERR_INVALID_STATE && g_off_writes == 1); /* no double release */
    CHECK(amusant_board_rail_claim() == ESP_ERR_INVALID_STATE && state().rail_claims == 0 && !rail_bit());
    CHECK(g_locks == g_unlocks && !g_locked);
}

/* The PMIC lock cannot be taken for the release: the claim is kept, the fault latched, the retry works. */
static void test_release_lock_timeout_keeps_claim(void)
{
    reset();
    CHECK(amusant_board_rail_claim() == ESP_OK);
    g_fail_locks = 3; /* all three attempts */
    CHECK(amusant_board_rail_release() == ESP_ERR_TIMEOUT);
    CHECK(state().rail_claims == 1 && rail_bit() && state().rail_fault && g_off_writes == 0);
    CHECK(amusant_board_rail_release() == ESP_OK && state().rail_claims == 0 && !rail_bit() && g_off_writes == 1);
    /* two claims and a failing last release: the first release only counts down */
    reset();
    CHECK(amusant_board_rail_claim() == ESP_OK && amusant_board_rail_claim() == ESP_OK);
    g_fail_updates = 2;
    CHECK(amusant_board_rail_release() == ESP_OK && state().rail_claims == 1 && !state().rail_fault);
    CHECK(amusant_board_rail_release() == ESP_FAIL && state().rail_claims == 1 && state().rail_fault);
    CHECK(amusant_board_rail_release() == ESP_FAIL && state().rail_claims == 1 && rail_bit()); /* still kept */
    CHECK(amusant_board_rail_release() == ESP_OK && state().rail_claims == 0 && !rail_bit());
    CHECK(g_locks == g_unlocks && !g_locked);
}

int main(void)
{
    test_claim_release_and_refcount();
    test_claim_refusals();
    test_release_failure_keeps_claim_latches_fault_and_retries();
    test_release_lock_timeout_keeps_claim();
    printf("board_rail_test: 4 test functions, %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}

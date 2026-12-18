/*
 * Amusant v2 (Jellii Unleashed): resource lease accounting (G1 task 4).
 *
 * A lease is a reservation of one board resource by one owner. The manager
 * only does accounting under a short lock; it never touches hardware and the
 * lock is never held across I2C, RMT or LVGL calls (design "Action broker /
 * policy / leases"). Physical acquisition happens after a successful
 * reservation and is undone before the release (amusant_ir.c).
 *
 * Bits are the AMUSANT_LEASE_* values of amusant_diag.h, so the diagnostic
 * snapshot prints the held set directly. Conflicts: IR_RX and IR_TX exclude
 * each other (one active IR transaction). Every lease is exclusive; sharing
 * of the EXT_5V rail with other board consumers is the board's reference
 * count (amusant_board.h), not a second lease.
 *
 * Plain C, no ESP-IDF dependency (host tests: tests/v2/amusant_ir_test.c).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "amusant_diag.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    AMUSANT_OWNER_NONE = 0,
    AMUSANT_OWNER_IR = 1,
    AMUSANT_OWNER_COUNT_
} amusant_owner_t;

/* Lock port: the ESP binding passes a FreeRTOS mutex (finite wait), host
 * tests pass counting fakes. A NULL lock means single-threaded use. */
typedef struct {
    bool (*lock)(void *ctx);   /* false: could not lock in time; the caller fails closed */
    void (*unlock)(void *ctx);
    void *ctx;
} amusant_lock_port_t;

#define AMUSANT_LEASE_SLOTS 6 /* bits 0..5 of AMUSANT_LEASE_KNOWN_MASK_ */

typedef struct {
    amusant_lock_port_t lk;
    uint32_t held;                          /* AMUSANT_LEASE_* bits */
    uint8_t owner[AMUSANT_LEASE_SLOTS];     /* amusant_owner_t per bit */
    uint32_t denied;                        /* reservations refused (busy or lock timeout) */
} amusant_lease_mgr_t;

void amusant_lease_init(amusant_lease_mgr_t *m, amusant_lock_port_t lk);

/* Reserves every bit of `mask` for `owner`, or none of them. Fails if a bit
 * or a conflicting bit is held, the mask has unknown bits, or the lock times
 * out. */
bool amusant_lease_try(amusant_lease_mgr_t *m, uint32_t mask, amusant_owner_t owner);

/* Releases the bits of `mask` that `owner` holds; returns those bits. Bits
 * held by another owner are left alone. */
uint32_t amusant_lease_release(amusant_lease_mgr_t *m, uint32_t mask, amusant_owner_t owner);

/* Currently held bits (for the diagnostic snapshot). 0 if the lock times out. */
uint32_t amusant_lease_held(amusant_lease_mgr_t *m);

#ifdef __cplusplus
}
#endif

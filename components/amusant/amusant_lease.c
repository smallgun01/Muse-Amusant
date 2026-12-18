/*
 * Amusant v2: resource lease accounting (host-testable, no ESP-IDF).
 * Compiled only with CONFIG_AMUSANT_IR (components/amusant/CMakeLists.txt).
 */
#include "amusant_lease.h"

#include <string.h>

_Static_assert(AMUSANT_LEASE_KNOWN_MASK_ == (1u << AMUSANT_LEASE_SLOTS) - 1u, "lease slots match the diag bits");

static bool take(amusant_lease_mgr_t *m)
{
    return m->lk.lock ? m->lk.lock(m->lk.ctx) : true;
}

static void give(amusant_lease_mgr_t *m)
{
    if (m->lk.unlock) {
        m->lk.unlock(m->lk.ctx);
    }
}

static uint32_t conflicts(uint32_t mask)
{
    uint32_t c = mask;
    if (mask & AMUSANT_LEASE_IR_RX) {
        c |= AMUSANT_LEASE_IR_TX;
    }
    if (mask & AMUSANT_LEASE_IR_TX) {
        c |= AMUSANT_LEASE_IR_RX;
    }
    return c;
}

void amusant_lease_init(amusant_lease_mgr_t *m, amusant_lock_port_t lk)
{
    memset(m, 0, sizeof(*m));
    m->lk = lk;
}

bool amusant_lease_try(amusant_lease_mgr_t *m, uint32_t mask, amusant_owner_t owner)
{
    if (!m || mask == 0 || (mask & ~(uint32_t)AMUSANT_LEASE_KNOWN_MASK_) || owner == AMUSANT_OWNER_NONE ||
        owner >= AMUSANT_OWNER_COUNT_) {
        return false;
    }
    if (!take(m)) {
        m->denied++; /* benign race on a statistic */
        return false;
    }
    bool ok = (m->held & conflicts(mask)) == 0;
    if (ok) {
        m->held |= mask;
        for (unsigned i = 0; i < AMUSANT_LEASE_SLOTS; i++) {
            if (mask & (1u << i)) {
                m->owner[i] = (uint8_t)owner;
            }
        }
    } else {
        m->denied++;
    }
    give(m);
    return ok;
}

uint32_t amusant_lease_release(amusant_lease_mgr_t *m, uint32_t mask, amusant_owner_t owner)
{
    if (!m || mask == 0) {
        return 0;
    }
    /* Release must not be lost: wait for the lock (the ESP port's lock waits
     * finitely; on its failure the bits stay held, which fails closed). */
    if (!take(m)) {
        return 0;
    }
    uint32_t released = 0;
    for (unsigned i = 0; i < AMUSANT_LEASE_SLOTS; i++) {
        uint32_t bit = 1u << i;
        if ((mask & bit) && (m->held & bit) && m->owner[i] == (uint8_t)owner) {
            m->held &= ~bit;
            m->owner[i] = AMUSANT_OWNER_NONE;
            released |= bit;
        }
    }
    give(m);
    return released;
}

uint32_t amusant_lease_held(amusant_lease_mgr_t *m)
{
    if (!m || !take(m)) {
        return 0;
    }
    uint32_t h = m->held;
    give(m);
    return h;
}

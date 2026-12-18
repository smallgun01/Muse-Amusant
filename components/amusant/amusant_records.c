/*
 * Amusant v2: the record resolver table (host-testable, no ESP-IDF).
 * Compiled only with CONFIG_AMUSANT_IR (components/amusant/CMakeLists.txt). Concurrency intent: amusant_records.h.
 */
#include "amusant_records.h"

#include <string.h>

static bool take(amusant_records_t *t)
{
    return t->lk.lock ? t->lk.lock(t->lk.ctx) : true;
}

static void give(amusant_records_t *t)
{
    if (t->lk.unlock) {
        t->lk.unlock(t->lk.ctx);
    }
}

void amusant_records_init(amusant_records_t *t, amusant_lock_port_t lk)
{
    memset(t, 0, sizeof(*t));
    t->lk = lk;
}

bool amusant_records_add(amusant_records_t *t, amusant_record_port_t port)
{
    if (!t || !port.resolve || !take(t)) {
        return false;
    }
    bool ok = false;
    for (size_t i = 0; i < AMUSANT_RECORD_PORTS && !ok; i++) {
        if (t->ports[i].resolve == port.resolve && t->ports[i].ctx == port.ctx) {
            ok = true; /* already registered */
        }
    }
    for (size_t i = 0; i < AMUSANT_RECORD_PORTS && !ok; i++) {
        if (!t->ports[i].resolve) {
            t->ports[i] = port; /* the pair is written under the lock, as a unit for every reader */
            ok = true;
        }
    }
    give(t);
    return ok;
}

amusant_status_t amusant_records_resolve(void *ctx, const char *record_id, amusant_source_t source,
                                         amusant_nec_frame_t *out)
{
    amusant_records_t *t = (amusant_records_t *)ctx;
    amusant_record_port_t snap[AMUSANT_RECORD_PORTS];
    if (!take(t)) {
        return AMUSANT_BUSY;
    }
    memcpy(snap, t->ports, sizeof(snap)); /* function and context together, under the lock */
    give(t);
    for (size_t i = 0; i < AMUSANT_RECORD_PORTS; i++) {
        if (snap[i].resolve) {
            amusant_status_t st = snap[i].resolve(snap[i].ctx, record_id, source, out);
            if (st != AMUSANT_NOT_FOUND) {
                return st;
            }
        }
    }
    return AMUSANT_NOT_FOUND;
}

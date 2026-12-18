/*
 * Amusant v2 (Jellii Unleashed): the record resolver table (host-testable, no ESP-IDF).
 *
 * Several owners each register a resolver for their own record IDs ("bench", "preview", "ir<N>"); the broker sees
 * one resolver that asks them in registration order and takes the first answer other than AMUSANT_NOT_FOUND.
 *
 * Concurrency intent: a resolver is a (function, context) pair and the two must always be used together.
 * Registration (any task) writes the pair under the table lock; resolution (the broker worker) copies the whole
 * table under the same lock and calls the resolvers from the copy with the lock released. So a lookup sees every
 * pair either complete or not at all (never a new function with an old context), a resolver may itself register
 * another one without deadlock, and a registration made during a lookup takes effect at the next lookup.
 * Entries are never removed or replaced, so a copied pair stays valid for the life of the program.
 */
#pragma once
#include <stdbool.h>
#include "amusant_broker.h"
#include "amusant_lease.h"
#ifdef __cplusplus
extern "C" {
#endif
#define AMUSANT_RECORD_PORTS 3u /* the bench, the Tools preview, the store */
typedef struct {
    amusant_lock_port_t lk; /* short, never held across a resolver call; NULL lock = single-threaded */
    amusant_record_port_t ports[AMUSANT_RECORD_PORTS];
} amusant_records_t;
void amusant_records_init(amusant_records_t *t, amusant_lock_port_t lk);
/* Idempotent. false: no free slot, a NULL resolver, or the lock could not be taken. */
bool amusant_records_add(amusant_records_t *t, amusant_record_port_t port);
/* The broker's resolver (amusant_record_port_t.resolve, ctx = the table). NOT_FOUND when no resolver owns the ID;
 * AMUSANT_BUSY if the lock could not be taken (nothing was resolved). */
amusant_status_t amusant_records_resolve(void *ctx, const char *record_id, amusant_source_t source,
                                         amusant_nec_frame_t *out);
#ifdef __cplusplus
}
#endif

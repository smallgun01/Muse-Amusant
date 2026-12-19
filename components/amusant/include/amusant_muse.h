/*
 * Amusant v2 (Jellii Unleashed): Muse command core for ir.list and ir.send
 * (G1 task 6, CONFIG_AMUSANT_IR_MUSE). Plain C, no ESP-IDF and no cJSON: host
 * tests build it (tests/v2/amusant_muse_test.c). The cJSON adapter that talks
 * to upstream's build_register_json() / on_ws_command() seams is
 * amusant_muse_json.c; the ESP binding is amusant_muse_esp.c.
 *
 * Rules (docs/v2/ir-muse.md):
 *  - Two commands only: ir.list (no parameters) and ir.send (id). No learn,
 *    delete, save, permission change or raw timings exist remotely.
 *  - Off at every boot: the on-device opt-in (Tools) lives in RAM only. Off:
 *    both commands answer "disabled" and touch nothing.
 *  - ir.list shows only records whose per-record Muse permission is on (id
 *    and label, nothing else). ir.send goes through the same broker, record
 *    resolver and driver as the local UI; a record without the permission is
 *    refused by the resolver.
 *  - The Noise/session task never waits for hardware: handle() either
 *    answers at once or returns pending and exactly one result follows from
 *    the broker worker or the store task (send port).
 *  - Link request IDs are deduplicated: a repeated ID is never executed
 *    twice (bounded cache, AMUSANT_MUSE_DEDUP entries for
 *    AMUSANT_MUSE_DEDUP_MS). Work from an older session generation is dropped.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "amusant_broker.h"
#include "amusant_store.h"
#include "amusant_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AMUSANT_MUSE_CMD_LIST "ir.list"
#define AMUSANT_MUSE_CMD_SEND "ir.send"
#define AMUSANT_MUSE_SLOTS 4u            /* requests in flight (waiting for the store load or for the broker) */
#define AMUSANT_MUSE_DEDUP 32u           /* completed requests remembered */
#define AMUSANT_MUSE_DEDUP_MS 60000u
#define AMUSANT_MUSE_REQID_MAX 47u       /* Link request ID: [A-Za-z0-9._:-], 1..47 */
#define AMUSANT_MUSE_START_MS 5000u      /* a send not started within this is dropped by the broker */
#define AMUSANT_MUSE_LOAD_MS 10000u      /* a request waiting for the store load is dropped after this */
#define AMUSANT_MUSE_RESULT_MAX 3072u    /* bound of one result text (ir.list worst case) */
#define AMUSANT_MUSE_PARAM_ID_MAX 32u    /* ir.send id: longer is invalid before any lookup */

typedef struct {
    amusant_status_t (*submit)(void *ctx, const amusant_request_t *req);
    size_t (*list)(void *ctx, amusant_store_entry_t *out, size_t cap, amusant_store_state_t *state);
    /* Queues one store load job; PENDING: amusant_muse_store_done() follows once. */
    amusant_status_t (*load)(void *ctx, uint32_t job_id);
    uint32_t (*now_ms)(void *ctx);
    /* Delivers the one result of an asynchronous request (JSON text, NUL-terminated). */
    void (*send)(void *ctx, uint64_t session_gen, const char *request_id, const char *json);
    void (*session)(void *ctx, uint32_t gen32);   /* broker: drop older queued Muse requests */
    void (*set_remote)(void *ctx, bool enabled);  /* broker policy */
    amusant_lock_port_t lock;                     /* short, never held across hardware */
    void *ctx;
} amusant_muse_port_t;

typedef enum { MUSE_SLOT_FREE = 0, MUSE_SLOT_WAIT_LOAD, MUSE_SLOT_QUEUED } amusant_muse_slot_state_t;

typedef struct {
    amusant_muse_slot_state_t state;
    bool is_list;
    char request_id[AMUSANT_MUSE_REQID_MAX + 1];
    uint64_t gen;
    uint32_t broker_id;
    uint32_t started_ms;
    char record[AMUSANT_RECORD_ID_MAX + 1];
    void *owner; /* the amusant_muse_t, for the broker's reply callback */
} amusant_muse_slot_t;

typedef struct {
    char request_id[AMUSANT_MUSE_REQID_MAX + 1];
    uint32_t at_ms;
    amusant_status_t status;
    bool used;
} amusant_muse_seen_t;

typedef struct {
    uint32_t handled, rejected, duplicates, completed, stale_dropped, disabled;
} amusant_muse_stats_t;

typedef struct {
    amusant_muse_port_t port;
    bool enabled;
    uint64_t gen;       /* newest session generation seen */
    uint32_t next_id;   /* broker request IDs */
    bool load_inflight;
    uint32_t load_id;
    uint8_t seen_head;
    amusant_muse_slot_t slot[AMUSANT_MUSE_SLOTS];
    amusant_muse_seen_t seen[AMUSANT_MUSE_DEDUP];
    amusant_muse_stats_t stats;
    char scratch[AMUSANT_MUSE_RESULT_MAX]; /* a list result completed on the store task (small stack); under the lock */
} amusant_muse_t;

void amusant_muse_init(amusant_muse_t *m, amusant_muse_port_t port);

/* The on-device opt-in. Off (default, every boot): commands answer "disabled",
 * queued Muse requests are dropped, requests waiting for the store are ended. */
void amusant_muse_set_enabled(amusant_muse_t *m, bool enabled);
bool amusant_muse_enabled(amusant_muse_t *m);

/* A new Link session (or the first command of one): older work never runs. */
void amusant_muse_session(amusant_muse_t *m, uint64_t gen);

bool amusant_muse_handles(const char *command);

/* What the adapter extracted from the request. params_ok is false for a
 * non-object or unknown/extra parameters; id is NULL when absent and
 * id_is_string false for a non-string id. */
typedef struct {
    bool params_ok;
    const char *id;
    bool id_is_string;
} amusant_muse_args_t;

/* true: `out` holds the complete result (answered now); false: pending, one
 * result follows through port.send. Never blocks on hardware or the store. */
bool amusant_muse_handle(amusant_muse_t *m, const char *command, const amusant_muse_args_t *args, const char *request_id,
                         uint64_t gen, char *out, size_t out_cap);

/* Completions (any task; no locks held by the caller). */
void amusant_muse_ir_done(void *slot_ctx, const amusant_reply_t *reply);
void amusant_muse_store_done(amusant_muse_t *m, const amusant_store_job_result_t *res);

/* The advertised schema, one table for the registration and the host tests. */
typedef struct {
    const char *name;
    const char *description;
    const char *param;      /* required parameter name or NULL */
    const char *param_desc; /* its description */
} amusant_muse_command_def_t;

#define AMUSANT_MUSE_COMMAND_COUNT 2u
const amusant_muse_command_def_t *amusant_muse_command_defs(void);

/* Result text builders (exposed for tests). */
size_t amusant_muse_error_json(char *out, size_t cap, const char *code, const char *message);
const char *amusant_muse_status_code(amusant_status_t s);

bool amusant_muse_request_id_valid(const char *request_id);

#ifdef __cplusplus
}
#endif

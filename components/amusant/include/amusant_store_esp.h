/*
 * Amusant v2 (Jellii Unleashed): ESP-IDF binding of the learned IR signal
 * store (CONFIG_AMUSANT_IR_STORE): NVS namespace "amusant_ir" in the default
 * "nvs" partition, no new partition or filesystem.
 *
 * Every NVS call runs on a task with an internal-RAM stack: store jobs on a
 * short-lived "amusant_st" task (stack in internal RAM, created per job,
 * deleted after it), the owner wipe on owner_data.c's caller (upstream does
 * its own NVS sweep there). The IR worker (PSRAM stack) only reads the RAM
 * copy through the record resolver. Nothing runs at boot.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "amusant_store.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AMUSANT_STORE_NVS_NAMESPACE "amusant_ir"
#define AMUSANT_STORE_TASK_STACK 4096u

typedef void (*amusant_store_done_fn)(void *ctx, const amusant_store_job_result_t *res);

/* Queues one job (one at a time): AMUSANT_PENDING, then done() is called once
 * on the store task. AMUSANT_BUSY while another job runs; AMUSANT_DENIED
 * after an owner wipe this boot; AMUSANT_RESOURCE_LOW if the state or the
 * task cannot be allocated. */
amusant_status_t amusant_store_esp_submit(const amusant_store_job_t *job, amusant_store_done_fn done, void *ctx);

/* RAM copy only (never NVS): safe from any task. */
size_t amusant_store_esp_list(amusant_store_entry_t *out, size_t cap, amusant_store_state_t *state);

typedef struct {
    bool initialized;
    amusant_store_state_t state;
    uint8_t count;
    uint32_t generation;
    amusant_store_stats_t stats;
} amusant_store_esp_status_t;

void amusant_store_esp_status(amusant_store_esp_status_t *out);

#if CONFIG_AMUSANT_IR_LEARN_LONG
/* RAM-only lookup of a learned long frame for wired-only bench readback (req 4.19). */
amusant_status_t amusant_store_esp_read_long(const char *record_id, amusant_source_t source,
                                             amusant_learnlong_frame_t *out);
/* RAM-only slot lookup for the TX path after amusant_store_resolve authorized the record. */
bool amusant_store_esp_load_long_slot(uint8_t proto, uint8_t slot_id, amusant_learnlong_frame_t *out);
#endif

/* owner_data.c seam (0005), on the forget's caller: closes the store at once
 * (every later access refused until the restart), then erases its records
 * and Muse permissions and reads them back. false: they could not all be
 * erased; the store stays closed and owner_data_forget() fails. */
bool amusant_owner_forget(const char *why);

#ifdef __cplusplus
}
#endif

/*
 * Amusant v2 (Jellii Unleashed): learned IR signal store (G1 task 5,
 * CONFIG_AMUSANT_IR_STORE). Plain C, no ESP-IDF dependency: host tests build
 * it (tests/v2/amusant_store_test.c); the ESP binding (amusant_store_esp.c)
 * implements the key-value port on NVS and runs every port call on a task
 * with an internal-RAM stack.
 *
 * Format (docs/v2/ir-store-ui.md section 1): one fixed-size image of all
 * records, kept twice under the keys "a" and "b" of one NVS namespace. A
 * commit writes the slot that does not hold the current image with the next
 * generation, reads it back and only then switches; the old slot stays
 * valid, so a commit that is interrupted at any point leaves either the old
 * or the new image (requirement 4.3; NVS multi-key commits are not assumed
 * transactional). Each image has a CRC-32 and every record is validated on
 * load. The key "w" is the owner-wipe tombstone: while it exists the store
 * refuses access and finishes the wipe first.
 *
 * Policy: only a confirmed local UI request writes (save, overwrite,
 * delete, Muse permission); the per-record Muse permission defaults to off
 * and is cleared by an overwrite; stable IDs ("ir<N>") are never reused
 * until an owner wipe.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "amusant_broker.h"
#include "amusant_lease.h"
#include "amusant_nec.h"
#include "amusant_types.h"
#if CONFIG_AMUSANT_IR_LEARN_LONG
#include "amusant_ir_learn_long.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define AMUSANT_STORE_CAPACITY 16u
#define AMUSANT_STORE_LABEL_MAX 24u          /* bytes of UTF-8, NUL-padded in the record */
#define AMUSANT_STORE_MAGIC 0x31524941u      /* "AIR1" little-endian */
#define AMUSANT_STORE_HEADER_BYTES 16u
#define AMUSANT_STORE_RECORD_BYTES 36u
#define AMUSANT_STORE_SCHEMA1_BYTES (AMUSANT_STORE_HEADER_BYTES + AMUSANT_STORE_CAPACITY * AMUSANT_STORE_RECORD_BYTES + 4u)
#if CONFIG_AMUSANT_IR_LEARN_LONG
#define AMUSANT_STORE_SCHEMA 2u              /* reads schema 1 (596 B) and writes schema 2 (868 B) */
#define AMUSANT_STORE_LONG_SLOTS AMUSANT_LONG_LEARN_MAX_RECORDS /* 4 learned long frames max (req 4.17) */
#define AMUSANT_STORE_LONG_SLOT_BYTES (4u + AMUSANT_LONG_LEARN_MAX_PAYLOAD) /* proto, len, rsv[2], bytes[64] = 68 B */
#define AMUSANT_STORE_IMAGE_BYTES (AMUSANT_STORE_SCHEMA1_BYTES + AMUSANT_STORE_LONG_SLOTS * AMUSANT_STORE_LONG_SLOT_BYTES)
#else
#define AMUSANT_STORE_SCHEMA 1u
#define AMUSANT_STORE_IMAGE_BYTES AMUSANT_STORE_SCHEMA1_BYTES
#endif
#define AMUSANT_STORE_ID_MAX 65535u
#define AMUSANT_STORE_KEY_A "a"
#define AMUSANT_STORE_KEY_B "b"
#define AMUSANT_STORE_KEY_WIPE "w"

/* NVS budget (docs/v2/ir-store-ui.md section 2). An NVS entry is 32 bytes; a
 * blob takes one index entry, one header entry per chunk (at most two for
 * this size) and its data entries. A write is refused unless, after it, at
 * least max(one page of entries, half of what was available before) stays
 * available for upstream. */
#define AMUSANT_NVS_ENTRY_BYTES 32u
#define AMUSANT_NVS_PAGE_ENTRIES 126u
#define AMUSANT_STORE_NVS_FLOOR_ENTRIES AMUSANT_NVS_PAGE_ENTRIES

typedef enum {
    AMUSANT_STORE_UNLOADED = 0, /* not read yet this boot */
    AMUSANT_STORE_READY,
    AMUSANT_STORE_DAMAGED,      /* keys exist but no image is valid: nothing usable; a save starts afresh */
    AMUSANT_STORE_INCOMPATIBLE, /* a newer schema: never read or overwritten */
    AMUSANT_STORE_IO_FAILED,    /* the last load could not read NVS; a later load retries */
    AMUSANT_STORE_WIPED,        /* owner data wiped this boot: refused until the restart */
    AMUSANT_STORE_FAILED_CLOSED,/* an owner wipe failed: refused until a wipe succeeds */
    AMUSANT_STORE_STATE_COUNT_
} amusant_store_state_t;

const char *amusant_store_state_name(amusant_store_state_t s);

typedef struct {
    uint16_t id;          /* 0: free slot */
    bool remote_allowed;  /* local opt-in for Muse (task 6); default false */
    amusant_nec_frame_t frame;
    char label[AMUSANT_STORE_LABEL_MAX + 1];
    /* A record this firmware cannot use (docs/v2/ir-tx-presets.md section 3): a kind byte it does not know, or a frame
     * variant or long-frame reference its codec does not accept. It is kept in the image byte for byte (so a rewrite
     * by this firmware loses nothing) but is hidden: not listed, not resolved, not changed. Only that record is
     * skipped; the rest of the store stays usable. kind: 0 = a NEC-kind record, else the raw kind byte. */
    uint8_t kind;
    bool unusable;
} amusant_store_record_t;

/* What the UI lists: no address or command. */
typedef struct {
    uint16_t id;
    bool remote_allowed;
    uint8_t variant;
    char label[AMUSANT_STORE_LABEL_MAX + 1];
} amusant_store_entry_t;

typedef struct {
    uint32_t generation;
    uint16_t next_id;
    uint8_t count;
    amusant_store_record_t rec[AMUSANT_STORE_CAPACITY];
#if CONFIG_AMUSANT_IR_LEARN_LONG
    /* 1-based slot_id maps to index (slot_id - 1); empty slot has proto == 0 && len == 0. */
    amusant_learnlong_frame_t long_slot[AMUSANT_STORE_LONG_SLOTS];
#endif
} amusant_store_image_t;

/* Key-value port on one namespace. Statuses: OK, NOT_FOUND (get, erase),
 * RESOURCE_LOW (no room), IO_ERROR. get: *len is the buffer size in and the
 * stored size out; a stored value larger than the buffer is AMUSANT_INVALID
 * (damage, or a key that still exists). */
typedef struct {
    amusant_status_t (*get)(void *ctx, const char *key, void *buf, size_t *len);
    amusant_status_t (*set)(void *ctx, const char *key, const void *buf, size_t len);
    amusant_status_t (*erase)(void *ctx, const char *key);
    amusant_status_t (*commit)(void *ctx);
    /* OK if writing `entries` more entries keeps the reserve (amusant_store_budget_ok). */
    amusant_status_t (*budget)(void *ctx, size_t entries);
    /* Entries still used by the namespace (wipe verification). */
    amusant_status_t (*used)(void *ctx, size_t *entries);
    void *ctx;
} amusant_kv_port_t;

typedef struct {
    uint32_t loads, commits, commit_failed, budget_refused, denied, wipes, wipe_failed, slot_invalid;
    uint32_t records_unusable; /* unusable (hidden) records in the current image; printed as "unusable" by the bench */
} amusant_store_stats_t;

typedef struct {
    amusant_kv_port_t kv;
    amusant_lock_port_t ram; /* short: state and image, never held across a port call */
    amusant_lock_port_t io;  /* serializes port calls (commits, loads, wipes) */
    amusant_store_state_t state;
    amusant_store_image_t img; /* current committed image (READY), else empty */
    int8_t slot;               /* 0 "a", 1 "b": holds img; -1 none */
    amusant_store_stats_t stats;
    /* Scratch, under the io lock (part of the struct, so the ESP binding keeps
     * it in PSRAM with the rest and off the store task's stack). */
    uint8_t buf[AMUSANT_STORE_IMAGE_BYTES];
    uint8_t vbuf[AMUSANT_STORE_IMAGE_BYTES];
    amusant_store_image_t work, work_b;
} amusant_store_t;

void amusant_store_init(amusant_store_t *st, amusant_kv_port_t kv, amusant_lock_port_t ram, amusant_lock_port_t io);

/* Reads both slots and the tombstone (finishing a pending wipe first).
 * READY returns AMUSANT_OK; a store already READY is not read again. */
amusant_status_t amusant_store_load(amusant_store_t *st);

amusant_store_state_t amusant_store_state(amusant_store_t *st);

/* RAM only, never touches the port: safe from any task. Returns the number
 * of entries copied (0 unless READY). */
size_t amusant_store_list(amusant_store_t *st, amusant_store_entry_t *out, size_t cap, amusant_store_state_t *state);
/* RAM only: how many records of the current image are unusable and hidden (amusant_store_record_t.unusable). They
 * still take capacity; only a delete of the whole store (wipe) removes them. 0 unless READY. */
size_t amusant_store_unusable_count(amusant_store_t *st);

/* Writes. Every one needs source AMUSANT_SRC_LOCAL_UI and confirmed = true
 * (the owner's physical confirmation), else AMUSANT_DENIED with no port call.
 * save: replace_id 0 adds a record (AMUSANT_RESOURCE_LOW when full or the
 * NVS budget refuses), otherwise overwrites that record keeping its ID and
 * clearing its Muse permission. *out_id: the record's ID. */
amusant_status_t amusant_store_save(amusant_store_t *st, amusant_source_t source, bool confirmed,
                                    const amusant_nec_frame_t *frame, uint16_t replace_id, uint16_t *out_id);
/* The same, with a validated label (amusant_store_label_valid) instead of the default "IR <id>"; an overwrite
 * takes the label too. NULL: as amusant_store_save. A bad label is AMUSANT_INVALID with no port call. */
amusant_status_t amusant_store_save_labeled(amusant_store_t *st, amusant_source_t source, bool confirmed,
                                            const amusant_nec_frame_t *frame, const char *label, uint16_t replace_id,
                                            uint16_t *out_id);
#if CONFIG_AMUSANT_IR_LEARN_LONG
/* Saves a validated learned long frame (task 24, req 4.17): local UI + confirmed only, max 4 slots, default remote off. */
amusant_status_t amusant_store_save_long(amusant_store_t *st, amusant_source_t source, bool confirmed,
                                         const amusant_learnlong_frame_t *lf, const char *label, uint16_t replace_id,
                                         uint16_t *out_id);
/* RAM-only lookup of a learned long frame by record ID (enforces remote_allowed for Muse; bench/local UI allowed). */
amusant_status_t amusant_store_read_long(amusant_store_t *st, const char *record_id, amusant_source_t source,
                                         amusant_learnlong_frame_t *out);
/* RAM-only slot read for the TX path after amusant_store_resolve already authorized the record for the caller's source. */
bool amusant_store_load_long_slot(amusant_store_t *st, uint8_t proto, uint8_t slot_id, amusant_learnlong_frame_t *out);
#endif
amusant_status_t amusant_store_delete(amusant_store_t *st, amusant_source_t source, bool confirmed, uint16_t id);
amusant_status_t amusant_store_set_remote(amusant_store_t *st, amusant_source_t source, bool confirmed, uint16_t id,
                                          bool allowed);

/* The broker's record port (amusant_record_port_t.resolve), RAM only.
 * AMUSANT_SRC_LOCAL_UI: any record; AMUSANT_SRC_MUSE: only records whose Muse
 * permission is on; other sources AMUSANT_DENIED. Not READY: UNAVAILABLE
 * (DENIED after a wipe). Unknown or malformed ID, or an unusable (hidden) record: NOT_FOUND. */
amusant_status_t amusant_store_resolve(void *st, const char *record_id, amusant_source_t source,
                                       amusant_nec_frame_t *out);

/* Owner change (unpair, reset, new owner; owner_data.c seam): refuses all
 * access at once, then erases both slots behind a tombstone and reads them
 * back. true: erased (refused until the restart). false: something stayed;
 * the store stays refused (FAILED_CLOSED) and the tombstone, if it could be
 * written, makes every later boot finish the wipe before any access. */
bool amusant_store_owner_wipe(amusant_store_t *st);

/* The same erase on a bare port (no loaded store needed). */
bool amusant_store_wipe_kv(const amusant_kv_port_t *kv);

/* "ir<N>" <-> N (1..65535, no leading zeros). parse returns 0 if invalid. */
uint16_t amusant_store_parse_id(const char *record_id);
void amusant_store_format_id(uint16_t id, char out[AMUSANT_RECORD_ID_MAX + 1]);

/* Serialization (exposed for tests). encode writes exactly
 * AMUSANT_STORE_IMAGE_BYTES; decode validates everything and returns
 * AMUSANT_OK, AMUSANT_INVALID (damaged) or AMUSANT_UNSUPPORTED (newer schema). */
void amusant_store_encode(const amusant_store_image_t *img, uint8_t out[AMUSANT_STORE_IMAGE_BYTES]);
amusant_status_t amusant_store_decode(const uint8_t *buf, size_t len, amusant_store_image_t *img);
uint32_t amusant_store_crc32(const uint8_t *buf, size_t len);
bool amusant_store_label_valid(const char *label);

/* NVS entries one blob of `bytes` may take, and the reserve rule. */
size_t amusant_store_nvs_entries(size_t bytes);
bool amusant_store_budget_ok(size_t available_entries, size_t need_entries);

/* Store jobs: the asynchronous unit the Tools UI submits and the ESP binding
 * runs on its internal-stack store task. */
typedef enum {
    AMUSANT_STORE_JOB_LOAD = 0,
    AMUSANT_STORE_JOB_SAVE,
    AMUSANT_STORE_JOB_DELETE,
    AMUSANT_STORE_JOB_SET_REMOTE,
    AMUSANT_STORE_JOB_COUNT_
} amusant_store_job_kind_t;

typedef struct {
    uint32_t id; /* caller-chosen, echoed in the result (stale-result check) */
    amusant_store_job_kind_t kind;
    amusant_source_t source;
    bool confirmed;
    amusant_nec_frame_t frame; /* SAVE (NEC / long_ref) */
#if CONFIG_AMUSANT_IR_LEARN_LONG
    bool is_long;              /* SAVE: save long_frame instead of frame */
    amusant_learnlong_frame_t long_frame;
#endif
    char label[AMUSANT_STORE_LABEL_MAX + 1]; /* SAVE: empty = default "IR <id>"; else the record's label */
    uint16_t record;           /* SAVE: 0 new, else overwrite; DELETE / SET_REMOTE: target */
    bool remote_allowed;       /* SET_REMOTE */
} amusant_store_job_t;

typedef struct {
    uint32_t id;
    amusant_store_job_kind_t kind;
    amusant_status_t status;
    uint16_t record;
} amusant_store_job_result_t;

void amusant_store_run_job(amusant_store_t *st, const amusant_store_job_t *job, amusant_store_job_result_t *res);

#ifdef __cplusplus
}
#endif

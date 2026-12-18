/*
 * Amusant v2 (Jellii Unleashed): bounded developer diagnostic snapshot.
 *
 * One on-demand snapshot of resource and state values, formatted as a single
 * JSON line. There is no background sampling task: values are read when the
 * wired console asks (">amusant.diag", CONFIG_AMUSANT_DIAG).
 *
 * Sanitization is by construction: the snapshot holds only integers, booleans
 * and enum values; every string in the output comes from a fixed table in
 * amusant_diag_format.c. No caller-provided text, identifiers, SSIDs, tokens
 * or addresses can reach the output.
 *
 * amusant_diag_format() is plain C with no ESP-IDF dependency so host tests
 * can build it (tests/v2/amusant_diag_test.c).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AMUSANT_DIAG_SCHEMA 1
/* Upper bound for one formatted snapshot including the terminating NUL.
 * tests/v2/amusant_diag_test.c checks that the worst case fits. */
#define AMUSANT_DIAG_LINE_MAX 448

/* Link (Muse Gadget SDK Link session) state as the caller observed it. */
typedef enum {
    AMUSANT_LINK_UNAVAILABLE = 0, /* not reported by the caller */
    AMUSANT_LINK_OFF,             /* Link task not running */
    AMUSANT_LINK_DISCONNECTED,    /* running, no session */
    AMUSANT_LINK_CONNECTED,       /* session up */
    AMUSANT_LINK_COUNT_
} amusant_link_state_t;

/* Feature flags compiled into the image (bit per feature). */
enum {
    AMUSANT_FLAG_DIAG = 1u << 0,
    AMUSANT_FLAG_IR = 1u << 1, /* CONFIG_AMUSANT_IR (G1 task 4) */
    AMUSANT_FLAG_KNOWN_MASK_ = AMUSANT_FLAG_DIAG | AMUSANT_FLAG_IR,
};

/* Resource leases (amusant_lease.h, G1 task 4). With CONFIG_AMUSANT_IR the
 * collector reports the lease manager's held set; otherwise it is empty. */
enum {
    AMUSANT_LEASE_IR_RX = 1u << 0,
    AMUSANT_LEASE_IR_TX = 1u << 1,
    AMUSANT_LEASE_RAIL_5V = 1u << 2,
    AMUSANT_LEASE_AUDIO_EXCL = 1u << 3,
    AMUSANT_LEASE_MOTION = 1u << 4,
    AMUSANT_LEASE_UI_TOOL = 1u << 5,
    AMUSANT_LEASE_KNOWN_MASK_ = (1u << 6) - 1u,
};

typedef struct {
    bool valid;       /* false: printed as null (unsupported or not measured) */
    uint32_t free;    /* bytes */
    uint32_t largest; /* largest contiguous free block, bytes */
    uint32_t minimum; /* minimum free since boot, bytes */
} amusant_heap_stat_t;

typedef struct {
    bool valid;
    uint32_t image_len; /* signed app length on flash (image + 4 KiB padding + signature sector), bytes */
    uint32_t slot_size; /* running app partition size, bytes */
} amusant_app_stat_t;

/* The console word (wired console only). */
#define AMUSANT_DIAG_WORD "amusant.diag"

/* Name of the upstream task that reads the physical USB/UART console
 * (muse_input.c serial_task, created as "muse_serial"; the only caller that
 * passes MUSE_LINE_WIRED). tests/v2/test_v2_tooling.py checks it against the
 * pinned SDK. */
#define AMUSANT_WIRED_CONSOLE_TASK "muse_serial"

/*
 * Signed on-flash app length from the unsigned length that
 * esp_image_get_metadata() reports (segments + checksum + appended SHA-256).
 * ESP-IDF v6.0.3 esp_image_format.c: process_appended_hash_and_sig() only
 * checks that the signature fits; verify_signature_and_adjust_image_len()
 * adds it. pad_to_sector (RSA and ECDSA-v2 schemes): the image is padded to a
 * 4 KiB boundary and then sig_block_len (sizeof(ets_secure_boot_signature_t),
 * 4096) follows. Otherwise (ECDSA v1) sig_block_len is appended directly.
 * Returns 0 on uint32 overflow (the caller reports the app section as null).
 */
uint32_t amusant_diag_signed_app_len(uint32_t unsigned_len, uint32_t sig_block_len, bool pad_to_sector);

/*
 * Positive wired-source decision for console words: true only if the SDK flag
 * says the line is not a Nordic UART line (not_wireless) AND the line is being
 * run on the wired console task (task_name equals AMUSANT_WIRED_CONSOLE_TASK).
 * A NULL task name is not wired. Upstream's ble_console() runs allow-listed
 * lines on the NimBLE host task with the wireless flag false; the task check
 * refuses those.
 */
bool amusant_diag_wired_source(bool not_wireless, const char *task_name);

typedef struct {
    uint64_t uptime_ms;          /* monotonic time of the measurement */
    int reset_reason;            /* esp_reset_reason_t value; out of range -> "invalid" */
    amusant_link_state_t link;
    uint32_t flags;              /* AMUSANT_FLAG_* */
    uint32_t leases;             /* AMUSANT_LEASE_*; unknown bits -> "other" */
    amusant_app_stat_t app;
    amusant_heap_stat_t internal; /* MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT */
    amusant_heap_stat_t dma;      /* MALLOC_CAP_DMA */
    amusant_heap_stat_t psram;    /* MALLOC_CAP_SPIRAM */
} amusant_diag_snapshot_t;

/*
 * Formats one snapshot as a JSON object without a trailing newline.
 * Returns the length written (excluding NUL), or -1 if s/out is NULL or the
 * output does not fit in cap; on -1 out (if non-NULL and cap > 0) holds "".
 * Never writes past cap and never returns a partial object.
 */
int amusant_diag_format(const amusant_diag_snapshot_t *s, char *out, size_t cap);

/* Fixed-table names used by the formatter (exposed for tests). */
const char *amusant_diag_reset_name(int reset_reason);
const char *amusant_diag_link_name(amusant_link_state_t link);

#if defined(ESP_PLATFORM)
/* Fills a snapshot from ESP-IDF heap, OTA/image and reset APIs. The caller
 * supplies the Link state (amusant does not depend on the Link code). */
void amusant_diag_collect(amusant_diag_snapshot_t *s, amusant_link_state_t link);

/*
 * Console word handler. Returns false if the line is not "amusant.diag".
 * wired: the caller's claim that the line is not a Nordic UART line
 * (!muse_input_line_wireless()). The handler also requires the calling task
 * to be the wired console task (amusant_diag_wired_source); otherwise it
 * prints "@amusant.diag error wired-only" and no snapshot.
 * Prints "@amusant.diag {json}" or "@amusant.diag error <reason>".
 */
bool amusant_diag_console(const char *line, bool wired, amusant_link_state_t link);
#endif

#ifdef __cplusplus
}
#endif

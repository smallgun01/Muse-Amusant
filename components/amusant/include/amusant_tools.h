/*
 * Amusant v2 (Jellii Unleashed): native Tools / IR screens (G1 task 5,
 * CONFIG_AMUSANT_TOOLS). Plain C, no ESP-IDF or LVGL dependency: host tests
 * drive it key by key (tests/v2/amusant_tools_test.c).
 *
 * The screens are text for the upstream two-button menu's own title, page
 * and hint labels (seam 0004 in muse_menu.c), so no LVGL object is created
 * here and none can dangle. The menu keeps its input routing: the pairing
 * prompt and the talk key are handled by muse_input.c before any key reaches
 * the menu, exactly as for the other menu pages (docs/v2/ir-store-ui.md).
 *
 * Every screen is a list: Down (side button) moves the cursor, Select
 * (front button) runs the focused line. Keyboard boards add Up and Back.
 * All work is asynchronous: IR learn and send go to the broker, store writes
 * to the store task; results come back through amusant_tools_ir_result() and
 * amusant_tools_store_result() on the UI task and are matched by request ID,
 * so a late result of a cancelled or closed operation is dropped.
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

/* Text bounds for the StickS3 menu page (135 px wide, 8 px unscii glyphs,
 * side-button hint strip): 13 characters per line; 14 for the title. */
#define AMUSANT_TOOLS_LINE_MAX 13u
#define AMUSANT_TOOLS_LINES 10u
#define AMUSANT_TOOLS_TITLE_MAX 14u
#define AMUSANT_TOOLS_HINT_MAX 10u
#define AMUSANT_TOOLS_LEARN_MS AMUSANT_IR_LEARN_TIMEOUT_MAX_MS
#define AMUSANT_TOOLS_START_MS 5000u     /* a request not started within this is dropped by the broker */
#define AMUSANT_TOOLS_GRACE_MS 3000u     /* no reply this long after the operation's own limit: treated as lost */
#define AMUSANT_TOOLS_PREVIEW_ID "preview"

/* Same values as muse_menu_key_t (the seam checks this at compile time). */
typedef enum {
    AMUSANT_TOOLS_KEY_DOWN = 0,
    AMUSANT_TOOLS_KEY_SELECT = 1,
    AMUSANT_TOOLS_KEY_UP = 2,
    AMUSANT_TOOLS_KEY_LEFT = 3,
    AMUSANT_TOOLS_KEY_RIGHT = 4,
    AMUSANT_TOOLS_KEY_BACK = 5,
} amusant_tools_key_t;

typedef enum {
    AMUSANT_TOOLS_HOME = 0,
    AMUSANT_TOOLS_IR_LIST,
    AMUSANT_TOOLS_LEARNING,
    AMUSANT_TOOLS_PREVIEW,
    AMUSANT_TOOLS_PICK_REPLACE,
    AMUSANT_TOOLS_RECORD,
    AMUSANT_TOOLS_CONFIRM,
    AMUSANT_TOOLS_WORKING,
    AMUSANT_TOOLS_RESULT,
    AMUSANT_TOOLS_PRESET_LIST, /* CONFIG_AMUSANT_IR_PRESETS only reaches it */
    AMUSANT_TOOLS_SCREEN_COUNT_
} amusant_tools_screen_t;

typedef enum { AMUSANT_TOOLS_OP_NONE = 0, AMUSANT_TOOLS_OP_LEARN, AMUSANT_TOOLS_OP_SEND, AMUSANT_TOOLS_OP_STORE } amusant_tools_op_t;

typedef enum {
    AMUSANT_TOOLS_ASK_NONE = 0,
    AMUSANT_TOOLS_ASK_REPLACE,
    AMUSANT_TOOLS_ASK_DELETE,
    AMUSANT_TOOLS_ASK_REMOTE_ON,
    AMUSANT_TOOLS_ASK_REMOTE_OFF,
    AMUSANT_TOOLS_ASK_MUSE_ON, /* the global Muse opt-in (task 6) */
    AMUSANT_TOOLS_ASK_PRESET,  /* add the picked curated preset as a record (CONFIG_AMUSANT_IR_PRESETS) */
} amusant_tools_confirm_t;

typedef struct {
    char title[AMUSANT_TOOLS_TITLE_MAX + 1];
    char body[(AMUSANT_TOOLS_LINE_MAX + 1) * AMUSANT_TOOLS_LINES + 1];
    char down[AMUSANT_TOOLS_HINT_MAX + 1];
    char select[AMUSANT_TOOLS_HINT_MAX + 1];
} amusant_tools_text_t;

typedef struct {
    amusant_status_t (*ir_submit)(void *ctx, const amusant_request_t *req);
    amusant_status_t (*ir_cancel)(void *ctx, uint32_t request_id);
    amusant_status_t (*store_submit)(void *ctx, const amusant_store_job_t *job); /* PENDING: one result follows */
    size_t (*store_list)(void *ctx, amusant_store_entry_t *out, size_t cap, amusant_store_state_t *state);
    uint32_t (*now_ms)(void *ctx);
    amusant_reply_fn ir_done; /* copied into every request; the binding forwards replies to amusant_tools_ir_result() */
    void *ir_done_ctx;
    void *ctx;
    /* The local Muse opt-in (task 6, CONFIG_AMUSANT_IR_MUSE). Both NULL: no "Muse" row. */
    bool (*muse_get)(void *ctx);
    void (*muse_set)(void *ctx, bool on);
} amusant_tools_port_t;

/* Internal: one screen as info lines and selectable items (rebuilt per key and render). */
#if CONFIG_AMUSANT_IR_EXT_RX
#define AMUSANT_TOOLS_MAX_ITEMS (AMUSANT_STORE_CAPACITY + 5u) /* list: Learn, Learn (ext), Add preset, Muse, records, Back */
#else
#define AMUSANT_TOOLS_MAX_ITEMS (AMUSANT_STORE_CAPACITY + 4u) /* list: Learn, Add preset, Muse, records, Back */
#endif
#define AMUSANT_TOOLS_MAX_INFO 5u
typedef struct {
    char text[AMUSANT_TOOLS_LINE_MAX - 1u]; /* after the "> " cursor */
    const char *hint;
    uint8_t act;
    uint16_t arg;
} amusant_tools_item_t;

typedef struct {
    char title[AMUSANT_TOOLS_TITLE_MAX + 1];
    char info[AMUSANT_TOOLS_MAX_INFO][AMUSANT_TOOLS_LINE_MAX + 1];
    uint8_t n_info;
    amusant_tools_item_t items[AMUSANT_TOOLS_MAX_ITEMS];
    uint8_t n_items;
    uint8_t back;
} amusant_tools_view_t;

typedef struct {
    amusant_tools_port_t port;
    amusant_tools_view_t view; /* scratch, kept with the state (PSRAM on the device), off the UI task's stack */
    amusant_tools_screen_t screen;
    uint8_t cursor;
    uint8_t top;
    /* store view (refreshed from the store's RAM copy) */
    amusant_store_entry_t entries[AMUSANT_STORE_CAPACITY];
    uint8_t n_entries;
    amusant_store_state_t store_state;
    bool load_requested;
    /* the learned frame awaiting Save or Discard (RAM only) */
    bool have_preview;
    amusant_nec_frame_t preview;
    char preview_label[AMUSANT_STORE_LABEL_MAX + 1]; /* a preset's label; empty for a learned frame */
#if CONFIG_AMUSANT_IR_LEARN_LONG
    bool have_long_preview;
    amusant_learnlong_frame_t long_preview;
#endif
    uint16_t sel_id; /* RECORD, CONFIRM */
    amusant_tools_confirm_t confirm;
    /* the one operation in flight */
    amusant_tools_op_t op;
    uint32_t op_id;
    uint32_t op_started_ms;
    uint32_t op_limit_ms;
    bool cancelling;
#if CONFIG_AMUSANT_IR_EXT_RX
    bool learn_ext; /* the learn in flight (or last started) listens on the external receiver */
#endif
    amusant_tools_screen_t working_return; /* where the result screen goes back to */
    uint32_t next_id;
    /* result screen */
    char msg1[AMUSANT_TOOLS_LINE_MAX + 1];
    char msg2[AMUSANT_TOOLS_LINE_MAX + 1];
    amusant_tools_screen_t result_return;
    uint32_t stale_dropped;
} amusant_tools_t;

/* first_id: request/job IDs start here (the binding keeps it across opens so
 * a late result of an earlier session never matches). */
void amusant_tools_open(amusant_tools_t *t, const amusant_tools_port_t *port, uint32_t first_id);

/* Returns false when the owner chose Exit (the menu shows its list again). */
bool amusant_tools_key(amusant_tools_t *t, amusant_tools_key_t key);

/* Results, on the UI task. Unknown or stale IDs are counted and dropped. */
void amusant_tools_ir_result(amusant_tools_t *t, const amusant_reply_t *reply);
void amusant_tools_store_result(amusant_tools_t *t, const amusant_store_job_result_t *res);

/* Periodic (UI refresh): lost-reply watchdog and the learn countdown. */
void amusant_tools_tick(amusant_tools_t *t);

/* True while an operation is in flight (the menu's idle close waits). */
bool amusant_tools_busy(const amusant_tools_t *t);

void amusant_tools_render(amusant_tools_t *t, amusant_tools_text_t *out);

/* Closing the menu (Exit, idle, screen off, call, video): cancels a learn;
 * any later result is dropped. Returns the next free ID. */
uint32_t amusant_tools_close(amusant_tools_t *t);

/* The learned frame for the "preview" record ID (local UI only). */
bool amusant_tools_preview(const amusant_tools_t *t, amusant_nec_frame_t *out);

/* Short, stable message for a status (<= AMUSANT_TOOLS_LINE_MAX characters). */
const char *amusant_tools_status_text(amusant_tools_op_t op, amusant_status_t s);

#ifdef __cplusplus
}
#endif

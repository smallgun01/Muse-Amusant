/*
 * Amusant v2: native Tools / IR screens (amusant_tools.h). Plain C, no
 * ESP-IDF or LVGL dependency, no network: every action goes to the local IR
 * broker or the local store. Compiled with CONFIG_AMUSANT_TOOLS.
 */
#include "amusant_tools.h"

#include <stdio.h>
#include <string.h>
#if CONFIG_AMUSANT_IR_PRESETS
#include "amusant_ir_presets.h"
#endif

#define ITEM_TEXT_MAX (AMUSANT_TOOLS_LINE_MAX - 2u) /* after the "> " cursor */
#define MAX_ITEMS AMUSANT_TOOLS_MAX_ITEMS
#define MAX_INFO AMUSANT_TOOLS_MAX_INFO
#define SEND_LIMIT_MS (AMUSANT_TOOLS_START_MS + 1000u + AMUSANT_TOOLS_GRACE_MS)
#define LEARN_LIMIT_MS (AMUSANT_TOOLS_START_MS + AMUSANT_TOOLS_LEARN_MS + AMUSANT_TOOLS_GRACE_MS)
#define STORE_LIMIT_MS (10000u + AMUSANT_TOOLS_GRACE_MS)

typedef enum {
    A_NONE = 0, A_OPEN_IR, A_EXIT, A_LEARN, A_RECORD, A_HOME, A_SAVE, A_REPLACE, A_TEST, A_DISCARD,
    A_PICK, A_PICK_BACK, A_SEND, A_REMOTE, A_DELETE, A_LIST, A_NO, A_YES, A_CANCEL, A_OK, A_MUSE,
    A_PRESETS, A_PRESET_PICK, /* CONFIG_AMUSANT_IR_PRESETS: "Add preset" and one table entry (arg = index) */
#if CONFIG_AMUSANT_IR_EXT_RX
    A_LEARN_EXT, /* "Learn (ext)": learn from the external receiver */
#endif
} act_t;

typedef amusant_tools_item_t item_t;
typedef amusant_tools_view_t view_t;

/* ------------------------------------------------------------ text helpers */

/* Copies at most max bytes of s without cutting a UTF-8 sequence. */
static void copy_trunc(char *dst, size_t max, const char *s)
{
    size_t n = strlen(s); /* every caller passes a NUL-terminated string */
    if (n > max) {
        n = max; /* s[max] exists: the string is longer */
        while (n > 0 && ((uint8_t)s[n] & 0xC0) == 0x80) {
            n--; /* s[n] continues a sequence: cut before its lead byte */
        }
    }
    memcpy(dst, s, n);
    dst[n] = '\0';
}

static void set_title(view_t *v, const char *s)
{
    copy_trunc(v->title, AMUSANT_TOOLS_TITLE_MAX, s);
}

static void info(view_t *v, const char *s)
{
    if (v->n_info < MAX_INFO) {
        copy_trunc(v->info[v->n_info++], AMUSANT_TOOLS_LINE_MAX, s);
    }
}

static void item(view_t *v, const char *text, const char *hint, act_t act, uint16_t arg)
{
    if (v->n_items < MAX_ITEMS) {
        item_t *it = &v->items[v->n_items++];
        copy_trunc(it->text, ITEM_TEXT_MAX, text);
        it->hint = hint;
        it->act = act;
        it->arg = arg;
    }
}

const char *amusant_tools_status_text(amusant_tools_op_t op, amusant_status_t s)
{
    switch (s) {
    case AMUSANT_OK: return op == AMUSANT_TOOLS_OP_LEARN ? "Learned" : op == AMUSANT_TOOLS_OP_STORE ? "Saved" : "Done";
    case AMUSANT_SENT: return "Sent";
    case AMUSANT_INVALID:
        return op == AMUSANT_TOOLS_OP_LEARN ? "Not NEC" : op == AMUSANT_TOOLS_OP_SEND ? "Bad record" : "Bad signal";
    case AMUSANT_NOT_FOUND: return "Not found";
    case AMUSANT_DENIED: return "Not allowed";
    case AMUSANT_BUSY: return "Busy, retry";
    case AMUSANT_TIMEOUT: return op == AMUSANT_TOOLS_OP_LEARN ? "No signal" : "Timed out";
    case AMUSANT_UNAVAILABLE: return op == AMUSANT_TOOLS_OP_STORE ? "Store not rdy" : "IR unavail.";
    case AMUSANT_RESOURCE_LOW: return op == AMUSANT_TOOLS_OP_STORE ? "Store full" : "Low memory";
    case AMUSANT_IO_ERROR: return op == AMUSANT_TOOLS_OP_STORE ? "Write failed" : "IR error";
    case AMUSANT_UNSUPPORTED: /* a send: IR off in this image, or a long-frame reference this image cannot send */
        return op == AMUSANT_TOOLS_OP_STORE ? "Store newer" : op == AMUSANT_TOOLS_OP_SEND ? "Unsupported" : "IR is off";
    case AMUSANT_CANCELLED: return "Cancelled";
    case AMUSANT_PREEMPTED: return "Audio busy";
    default: return "Failed";
    }
}

static const char *store_state_text(amusant_store_state_t s)
{
    switch (s) {
    case AMUSANT_STORE_UNLOADED: return "Loading...";
    case AMUSANT_STORE_DAMAGED: return "Store damaged";
    case AMUSANT_STORE_INCOMPATIBLE: return "Store newer";
    case AMUSANT_STORE_IO_FAILED: return "Store error";
    case AMUSANT_STORE_WIPED:
    case AMUSANT_STORE_FAILED_CLOSED: return "Store locked";
    default: return NULL;
    }
}

/* ------------------------------------------------------------ model */

static uint32_t now(const amusant_tools_t *t)
{
    return t->port.now_ms(t->port.ctx);
}

static void go(amusant_tools_t *t, amusant_tools_screen_t s)
{
    t->screen = s;
    t->cursor = 0;
    t->top = 0;
}

static void result(amusant_tools_t *t, const char *m1, const char *m2, amusant_tools_screen_t back)
{
    copy_trunc(t->msg1, AMUSANT_TOOLS_LINE_MAX, m1 ? m1 : "");
    copy_trunc(t->msg2, AMUSANT_TOOLS_LINE_MAX, m2 ? m2 : "");
    t->result_return = back;
    go(t, AMUSANT_TOOLS_RESULT);
}

/* The frame awaiting Save is gone; so is the label a preset gave it (a learned frame has none). */
static void drop_preview(amusant_tools_t *t)
{
    t->have_preview = false;
    t->preview_label[0] = '\0';
#if CONFIG_AMUSANT_IR_LEARN_LONG
    t->have_long_preview = false;
    memset(&t->long_preview, 0, sizeof(t->long_preview));
#endif
}
static void refresh_store(amusant_tools_t *t)
{
    amusant_store_state_t s = AMUSANT_STORE_UNLOADED;
    size_t n = t->port.store_list(t->port.ctx, t->entries, AMUSANT_STORE_CAPACITY, &s);
    t->n_entries = (uint8_t)(n > AMUSANT_STORE_CAPACITY ? AMUSANT_STORE_CAPACITY : n);
    t->store_state = s;
}

static const amusant_store_entry_t *entry(const amusant_tools_t *t, uint16_t id)
{
    for (unsigned i = 0; i < t->n_entries; i++) {
        if (t->entries[i].id == id) {
            return &t->entries[i];
        }
    }
    return NULL;
}

static void request_load(amusant_tools_t *t)
{
    if (t->load_requested || t->store_state == AMUSANT_STORE_READY) {
        return;
    }
    amusant_store_job_t job;
    memset(&job, 0, sizeof(job));
    job.id = t->next_id++;
    job.kind = AMUSANT_STORE_JOB_LOAD;
    job.source = AMUSANT_SRC_LOCAL_UI;
    if (t->port.store_submit(t->port.ctx, &job) == AMUSANT_PENDING) {
        t->load_requested = true; /* one per open; the list shows the state meanwhile */
    }
}

void amusant_tools_open(amusant_tools_t *t, const amusant_tools_port_t *port, uint32_t first_id)
{
    memset(t, 0, sizeof(*t));
    t->port = *port;
    t->next_id = first_id ? first_id : 1;
    t->store_state = AMUSANT_STORE_UNLOADED;
    go(t, AMUSANT_TOOLS_HOME);
}

static void begin_op(amusant_tools_t *t, amusant_tools_op_t op, uint32_t id, uint32_t limit, amusant_tools_screen_t ret)
{
    t->op = op;
    t->op_id = id;
    t->op_started_ms = now(t);
    t->op_limit_ms = limit;
    t->cancelling = false;
    t->working_return = ret;
}

static void end_op(amusant_tools_t *t)
{
    t->op = AMUSANT_TOOLS_OP_NONE;
    t->op_id = 0; /* retired: a late result no longer matches */
    t->cancelling = false;
}

static void start_learn(amusant_tools_t *t)
{
    amusant_request_t req;
    memset(&req, 0, sizeof(req));
    req.id = t->next_id++;
    req.source = AMUSANT_SRC_LOCAL_UI;
    req.kind = AMUSANT_ACT_IR_LEARN;
    req.expires_ms = now(t) + AMUSANT_TOOLS_START_MS;
    req.arg.learn.timeout_ms = AMUSANT_TOOLS_LEARN_MS;
    req.done = t->port.ir_done;
    req.done_ctx = t->port.ir_done_ctx;
    drop_preview(t);
    amusant_status_t r = t->port.ir_submit(t->port.ctx, &req);
    if (r == AMUSANT_PENDING) {
#if CONFIG_AMUSANT_IR_EXT_RX
        t->learn_ext = false;
#endif
        begin_op(t, AMUSANT_TOOLS_OP_LEARN, req.id, LEARN_LIMIT_MS, AMUSANT_TOOLS_IR_LIST);
        go(t, AMUSANT_TOOLS_LEARNING);
    } else {
        result(t, amusant_tools_status_text(AMUSANT_TOOLS_OP_LEARN, r), NULL, AMUSANT_TOOLS_IR_LIST);
    }
}

#if CONFIG_AMUSANT_IR_EXT_RX
/* The same bounded local learn as start_learn, on the external receiver (CONFIG_AMUSANT_IR_EXT_RX): local UI source only. */
static void start_learn_ext(amusant_tools_t *t)
{
    amusant_request_t req;
    memset(&req, 0, sizeof(req));
    req.id = t->next_id++;
    req.source = AMUSANT_SRC_LOCAL_UI;
    req.kind = AMUSANT_ACT_IR_LEARN_EXT;
    req.expires_ms = now(t) + AMUSANT_TOOLS_START_MS;
    req.arg.learn.timeout_ms = AMUSANT_TOOLS_LEARN_MS;
    req.done = t->port.ir_done;
    req.done_ctx = t->port.ir_done_ctx;
    drop_preview(t);
    amusant_status_t r = t->port.ir_submit(t->port.ctx, &req);
    if (r == AMUSANT_PENDING) {
        t->learn_ext = true;
        begin_op(t, AMUSANT_TOOLS_OP_LEARN, req.id, LEARN_LIMIT_MS, AMUSANT_TOOLS_IR_LIST);
        go(t, AMUSANT_TOOLS_LEARNING);
    } else {
        result(t, amusant_tools_status_text(AMUSANT_TOOLS_OP_LEARN, r), NULL, AMUSANT_TOOLS_IR_LIST);
    }
}
#endif

static void start_send(amusant_tools_t *t, const char *record_id, amusant_tools_screen_t ret)
{
    amusant_request_t req;
    memset(&req, 0, sizeof(req));
    req.id = t->next_id++;
    req.source = AMUSANT_SRC_LOCAL_UI;
    req.kind = AMUSANT_ACT_IR_SEND;
    req.expires_ms = now(t) + AMUSANT_TOOLS_START_MS;
    copy_trunc(req.arg.send.record_id, AMUSANT_RECORD_ID_MAX, record_id);
    req.arg.send.repeats = 0;
    req.done = t->port.ir_done;
    req.done_ctx = t->port.ir_done_ctx;
    amusant_status_t r = t->port.ir_submit(t->port.ctx, &req);
    if (r == AMUSANT_PENDING) {
        begin_op(t, AMUSANT_TOOLS_OP_SEND, req.id, SEND_LIMIT_MS, ret);
        go(t, AMUSANT_TOOLS_WORKING);
    } else {
        result(t, amusant_tools_status_text(AMUSANT_TOOLS_OP_SEND, r), NULL, ret);
    }
}

/* ret_ok / ret_fail: where the result screen returns. */
static void start_store(amusant_tools_t *t, amusant_store_job_kind_t kind, uint16_t record, bool allowed,
                        amusant_tools_screen_t ret_fail)
{
    amusant_store_job_t job;
    memset(&job, 0, sizeof(job));
    job.id = t->next_id++;
    job.kind = kind;
    job.source = AMUSANT_SRC_LOCAL_UI;
    job.confirmed = true; /* only reached from Save on the preview or Yes on a confirmation */
    job.record = record;
    job.remote_allowed = allowed;
    if (kind == AMUSANT_STORE_JOB_SAVE) {
#if CONFIG_AMUSANT_IR_LEARN_LONG
        if (t->have_long_preview) {
            job.is_long = true;
            job.long_frame = t->long_preview;
        } else {
            job.frame = t->preview;
        }
#else
        job.frame = t->preview;
#endif
        copy_trunc(job.label, AMUSANT_STORE_LABEL_MAX, t->preview_label); /* empty: the store's default label */
    }
    amusant_status_t r = t->port.store_submit(t->port.ctx, &job);
    if (r == AMUSANT_PENDING) {
        begin_op(t, AMUSANT_TOOLS_OP_STORE, job.id, STORE_LIMIT_MS, ret_fail);
        go(t, AMUSANT_TOOLS_WORKING);
    } else {
        result(t, amusant_tools_status_text(AMUSANT_TOOLS_OP_STORE, r), NULL, ret_fail);
    }
}

/* The screen as a list: info lines, then selectable items. */
static void build(amusant_tools_t *t, view_t *v)
{
    memset(v, 0, sizeof(*v));
    char line[AMUSANT_TOOLS_LINE_MAX + 1];
    switch (t->screen) {
    case AMUSANT_TOOLS_HOME:
        set_title(v, "TOOLS");
        item(v, "IR remote", "Open", A_OPEN_IR, 0);
        item(v, "Exit", "Exit", A_EXIT, 0);
        v->back = A_EXIT;
        break;
    case AMUSANT_TOOLS_IR_LIST: {
        set_title(v, "IR REMOTE");
        const char *s = store_state_text(t->store_state);
        if (s) {
            info(v, s);
        } else if (!t->n_entries) {
            info(v, "No signals");
        }
        item(v, "Learn new", "Learn", A_LEARN, 0);
#if CONFIG_AMUSANT_IR_EXT_RX
        item(v, "Learn (ext)", "Learn", A_LEARN_EXT, 0);
#endif
#if CONFIG_AMUSANT_IR_PRESETS
        item(v, "Add preset", "Open", A_PRESETS, 0);
#endif
        if (t->port.muse_get && t->port.muse_set) {
            item(v, t->port.muse_get(t->port.ctx) ? "Muse: ON" : "Muse: off", "Change", A_MUSE, 0);
        }
        for (unsigned i = 0; i < t->n_entries; i++) {
            char name[ITEM_TEXT_MAX + 1];
            copy_trunc(name, ITEM_TEXT_MAX - 2u, t->entries[i].label);
            snprintf(line, sizeof(line), "%s%s", name, t->entries[i].remote_allowed ? " M" : "");
            item(v, line, "Open", A_RECORD, t->entries[i].id);
        }
        item(v, "Back", "Back", A_HOME, 0);
        v->back = A_HOME;
        break;
    }
#if CONFIG_AMUSANT_IR_PRESETS
    case AMUSANT_TOOLS_PRESET_LIST:
        set_title(v, "PRESETS");
        info(v, "Pick one:");
        for (size_t i = 0; i < amusant_preset_count() && i < AMUSANT_PRESET_MAX; i++) {
            item(v, amusant_preset_get(i)->label, "Pick", A_PRESET_PICK, (uint16_t)i);
        }
        item(v, "Back", "Back", A_LIST, 0);
        v->back = A_LIST;
        break;
#endif
    case AMUSANT_TOOLS_LEARNING: {
        set_title(v, "LEARN");
        if (t->cancelling) {
            info(v, "Cancelling...");
            break; /* no item: keys wait for the result */
        }
        uint32_t el = now(t) - t->op_started_ms;
        uint32_t left = el >= AMUSANT_TOOLS_LEARN_MS ? 0 : (AMUSANT_TOOLS_LEARN_MS - el + 999u) / 1000u;
#if CONFIG_AMUSANT_IR_EXT_RX
        if (t->learn_ext) {
            info(v, "Aim remote at");
            info(v, "ext receiver,");
            info(v, "30 cm or more"); /* vendor guidance: at least 30 cm apart (design 10.7) */
            info(v, "away. 1 key.");
        } else
#endif
        {
            info(v, "Aim remote at");
            info(v, "Jellii, press");
            info(v, "one key.");
        }
        snprintf(line, sizeof(line), "%u s left", (unsigned)(left > 99u ? 99u : left));
        info(v, line);
        item(v, "Cancel", "Cancel", A_CANCEL, 0);
        v->back = A_CANCEL;
        break;
    }
    case AMUSANT_TOOLS_PREVIEW:
        set_title(v, "NEW SIGNAL");
#if CONFIG_AMUSANT_IR_LEARN_LONG
        if (t->have_long_preview) {
            /* design 11.3: show only protocol and length, never an address or bytes */
            info(v, "AC344 learned");
            snprintf(line, sizeof(line), "%u bytes", (unsigned)t->long_preview.len);
            info(v, line);
            if (t->n_entries >= AMUSANT_STORE_CAPACITY) {
                info(v, "Store full");
                item(v, "Replace...", "Pick", A_REPLACE, 0);
            } else {
                item(v, "Save", "Save", A_SAVE, 0);
            }
            item(v, "Discard", "Discard", A_DISCARD, 0);
            v->back = A_DISCARD;
            break;
        }
#endif
        info(v, t->preview.variant == AMUSANT_FRAME_LONG_REF ? "Built-in long frame"
                 : t->preview.variant == AMUSANT_NEC_EXTENDED ? "NEC extended" : "NEC standard");
        snprintf(line, sizeof(line), "Tag %04X", (unsigned)amusant_nec_fingerprint(&t->preview));
        info(v, line);
        if (t->n_entries >= AMUSANT_STORE_CAPACITY) {
            info(v, "Store full");
            item(v, "Replace...", "Pick", A_REPLACE, 0);
        } else {
            item(v, "Save", "Save", A_SAVE, 0);
        }
        item(v, "Test send", "Send", A_TEST, 0);
        item(v, "Discard", "Discard", A_DISCARD, 0);
        v->back = A_DISCARD;
        break;
    case AMUSANT_TOOLS_PICK_REPLACE:
        set_title(v, "REPLACE");
        info(v, "Pick one:");
        for (unsigned i = 0; i < t->n_entries; i++) {
            item(v, t->entries[i].label, "Pick", A_PICK, t->entries[i].id);
        }
        item(v, "Cancel", "Cancel", A_PICK_BACK, 0);
        v->back = A_PICK_BACK;
        break;
    case AMUSANT_TOOLS_RECORD: {
        const amusant_store_entry_t *e = entry(t, t->sel_id);
        if (!e) { /* gone (deleted, wiped): back to the list */
            go(t, AMUSANT_TOOLS_IR_LIST);
            build(t, v);
            return;
        }
        set_title(v, e->label);
        info(v, e->remote_allowed ? "Muse: allowed" : "Muse: off");
        item(v, "Send", "Send", A_SEND, e->id);
        item(v, e->remote_allowed ? "Muse: stop" : "Muse: allow", "Change", A_REMOTE, e->id);
        item(v, "Delete", "Delete", A_DELETE, e->id);
        item(v, "Back", "Back", A_LIST, 0);
        v->back = A_LIST;
        break;
    }
    case AMUSANT_TOOLS_CONFIRM: {
        set_title(v, "CONFIRM");
        if (t->confirm == AMUSANT_TOOLS_ASK_MUSE_ON) {
            info(v, "Let Muse use");
            info(v, "the signals");
            info(v, "you allowed?");
            info(v, "(off at boot)");
#if CONFIG_AMUSANT_IR_PRESETS
        } else if (t->confirm == AMUSANT_TOOLS_ASK_PRESET) {
            char name[AMUSANT_TOOLS_LINE_MAX];
            copy_trunc(name, AMUSANT_TOOLS_LINE_MAX - 1u, t->preview_label);
            info(v, "Add preset");
            snprintf(line, sizeof(line), "%s?", name);
            info(v, line);
            info(v, "(Muse off)");
#endif
        } else {
            const amusant_store_entry_t *e = entry(t, t->sel_id);
            char name[AMUSANT_TOOLS_LINE_MAX];
            copy_trunc(name, AMUSANT_TOOLS_LINE_MAX - 1u, e ? e->label : "?");
            static const char *const ask[] = {"", "Replace", "Delete", "Let Muse send", "Stop Muse"};
            info(v, ask[t->confirm <= AMUSANT_TOOLS_ASK_REMOTE_OFF ? t->confirm : 0]);
            snprintf(line, sizeof(line), "%s?", name);
            info(v, line);
        }
        item(v, "No", "No", A_NO, 0); /* focused first: a double press never confirms */
        item(v, "Yes", "Yes", A_YES, 0);
        v->back = A_NO;
        break;
    }
    case AMUSANT_TOOLS_WORKING:
        set_title(v, t->op == AMUSANT_TOOLS_OP_SEND ? "SEND" : "STORE");
        info(v, t->op == AMUSANT_TOOLS_OP_SEND ? "Sending..." : "Saving...");
        break; /* no item: keys are ignored until the result */
    case AMUSANT_TOOLS_RESULT:
        set_title(v, "IR");
        info(v, t->msg1);
        if (t->msg2[0]) {
            info(v, t->msg2);
        }
        item(v, "OK", "OK", A_OK, 0);
        v->back = A_OK;
        break;
    default:
        go(t, AMUSANT_TOOLS_HOME);
        build(t, v);
        return;
    }
    if (v->n_items == 0) {
        t->cursor = 0;
    } else if (t->cursor >= v->n_items) {
        t->cursor = (uint8_t)(v->n_items - 1u);
    }
}

static void do_act(amusant_tools_t *t, const view_t *v, act_t act, uint16_t arg, bool *open)
{
    char rid[AMUSANT_RECORD_ID_MAX + 1];
    switch (act) {
    case A_OPEN_IR:
        refresh_store(t);
        request_load(t);
        go(t, AMUSANT_TOOLS_IR_LIST);
        break;
    case A_EXIT:
        *open = false;
        break;
    case A_LEARN:
        if (t->op == AMUSANT_TOOLS_OP_NONE) {
            start_learn(t);
        }
        break;
#if CONFIG_AMUSANT_IR_EXT_RX
    case A_LEARN_EXT:
        if (t->op == AMUSANT_TOOLS_OP_NONE) {
            start_learn_ext(t);
        }
        break;
#endif
    case A_RECORD:
        t->sel_id = arg;
        go(t, AMUSANT_TOOLS_RECORD);
        break;
#if CONFIG_AMUSANT_IR_PRESETS
    case A_PRESETS:
        go(t, AMUSANT_TOOLS_PRESET_LIST);
        break;
    case A_PRESET_PICK: {
        amusant_nec_frame_t f;
        const amusant_preset_t *p = amusant_preset_get(arg);
        if (t->op != AMUSANT_TOOLS_OP_NONE) {
            break;
        }
        if (!p || !amusant_preset_frame(arg, &f)) {
            result(t, "Bad preset", NULL, AMUSANT_TOOLS_PRESET_LIST);
            break;
        }
        t->preview = f; /* the frame waits for the owner's Yes, like a learned one waits for Save */
        t->have_preview = true;
        copy_trunc(t->preview_label, AMUSANT_STORE_LABEL_MAX, p->label);
        t->confirm = AMUSANT_TOOLS_ASK_PRESET;
        go(t, AMUSANT_TOOLS_CONFIRM);
        break;
    }
#endif
    case A_HOME:
        go(t, AMUSANT_TOOLS_HOME);
        break;
    case A_LIST:
        go(t, AMUSANT_TOOLS_IR_LIST);
        break;
    case A_SAVE:
        if (t->have_preview && t->op == AMUSANT_TOOLS_OP_NONE) {
            start_store(t, AMUSANT_STORE_JOB_SAVE, 0, false, AMUSANT_TOOLS_PREVIEW);
        }
        break;
    case A_REPLACE:
        go(t, AMUSANT_TOOLS_PICK_REPLACE);
        break;
    case A_PICK:
        t->sel_id = arg;
        t->confirm = AMUSANT_TOOLS_ASK_REPLACE;
        go(t, AMUSANT_TOOLS_CONFIRM);
        break;
    case A_PICK_BACK:
        go(t, AMUSANT_TOOLS_PREVIEW);
        break;
    case A_TEST:
        if (t->have_preview && t->op == AMUSANT_TOOLS_OP_NONE) {
            start_send(t, AMUSANT_TOOLS_PREVIEW_ID, AMUSANT_TOOLS_PREVIEW);
        }
        break;
    case A_DISCARD:
        drop_preview(t);
        go(t, AMUSANT_TOOLS_IR_LIST);
        break;
    case A_SEND:
        if (t->op == AMUSANT_TOOLS_OP_NONE) {
            amusant_store_format_id(arg, rid);
            start_send(t, rid, AMUSANT_TOOLS_RECORD);
        }
        break;
    case A_REMOTE: {
        const amusant_store_entry_t *e = entry(t, arg);
        t->sel_id = arg;
        t->confirm = e && e->remote_allowed ? AMUSANT_TOOLS_ASK_REMOTE_OFF : AMUSANT_TOOLS_ASK_REMOTE_ON;
        go(t, AMUSANT_TOOLS_CONFIRM);
        break;
    }
    case A_DELETE:
        t->sel_id = arg;
        t->confirm = AMUSANT_TOOLS_ASK_DELETE;
        go(t, AMUSANT_TOOLS_CONFIRM);
        break;
    case A_MUSE:
        if (t->port.muse_get && t->port.muse_set) {
            if (t->port.muse_get(t->port.ctx)) {
                t->port.muse_set(t->port.ctx, false); /* turning it off never asks */
            } else {
                t->confirm = AMUSANT_TOOLS_ASK_MUSE_ON;
                go(t, AMUSANT_TOOLS_CONFIRM);
            }
        }
        break;
    case A_NO:
        if (t->confirm == AMUSANT_TOOLS_ASK_PRESET) {
            drop_preview(t); /* nothing was written */
            go(t, AMUSANT_TOOLS_PRESET_LIST);
            t->confirm = AMUSANT_TOOLS_ASK_NONE;
            break;
        }
        go(t, t->confirm == AMUSANT_TOOLS_ASK_REPLACE  ? AMUSANT_TOOLS_PREVIEW
              : t->confirm == AMUSANT_TOOLS_ASK_MUSE_ON ? AMUSANT_TOOLS_IR_LIST
                                                        : AMUSANT_TOOLS_RECORD);
        t->confirm = AMUSANT_TOOLS_ASK_NONE;
        break;
    case A_YES:
        if (t->op != AMUSANT_TOOLS_OP_NONE) {
            break;
        }
        switch (t->confirm) {
        case AMUSANT_TOOLS_ASK_MUSE_ON:
            if (t->port.muse_set) {
                t->port.muse_set(t->port.ctx, true); /* RAM only: off again at every boot */
            }
            t->confirm = AMUSANT_TOOLS_ASK_NONE;
            go(t, AMUSANT_TOOLS_IR_LIST);
            break;
        case AMUSANT_TOOLS_ASK_PRESET:
            t->confirm = AMUSANT_TOOLS_ASK_NONE;
            if (!t->have_preview) {
                go(t, AMUSANT_TOOLS_PRESET_LIST);
            } else if (t->n_entries >= AMUSANT_STORE_CAPACITY) {
                go(t, AMUSANT_TOOLS_PICK_REPLACE); /* full: the same replace pick and confirmation as a learned signal */
            } else {
                start_store(t, AMUSANT_STORE_JOB_SAVE, 0, false, AMUSANT_TOOLS_PRESET_LIST);
            }
            break;
        case AMUSANT_TOOLS_ASK_REPLACE:
            if (t->have_preview) {
                start_store(t, AMUSANT_STORE_JOB_SAVE, t->sel_id, false, AMUSANT_TOOLS_PREVIEW);
            }
            break;
        case AMUSANT_TOOLS_ASK_DELETE:
            start_store(t, AMUSANT_STORE_JOB_DELETE, t->sel_id, false, AMUSANT_TOOLS_RECORD);
            break;
        case AMUSANT_TOOLS_ASK_REMOTE_ON:
        case AMUSANT_TOOLS_ASK_REMOTE_OFF:
            start_store(t, AMUSANT_STORE_JOB_SET_REMOTE, t->sel_id, t->confirm == AMUSANT_TOOLS_ASK_REMOTE_ON,
                        AMUSANT_TOOLS_RECORD);
            break;
        default:
            go(t, AMUSANT_TOOLS_IR_LIST);
            break;
        }
        break;
    case A_CANCEL:
        if (t->op == AMUSANT_TOOLS_OP_LEARN && !t->cancelling) {
            t->port.ir_cancel(t->port.ctx, t->op_id); /* the broker's cancelled reply ends it */
            t->cancelling = true;
        }
        break;
    case A_OK:
        go(t, t->result_return);
        if (t->screen == AMUSANT_TOOLS_PREVIEW && !t->have_preview) {
            go(t, AMUSANT_TOOLS_IR_LIST);
        }
        break;
    default:
        break;
    }
    (void)v;
}

bool amusant_tools_key(amusant_tools_t *t, amusant_tools_key_t key)
{
    if (t->screen == AMUSANT_TOOLS_IR_LIST || t->screen == AMUSANT_TOOLS_RECORD ||
        t->screen == AMUSANT_TOOLS_PICK_REPLACE || t->screen == AMUSANT_TOOLS_PREVIEW || t->screen == AMUSANT_TOOLS_PRESET_LIST ||
        t->screen == AMUSANT_TOOLS_CONFIRM) {
        refresh_store(t);
    }
    view_t *v = &t->view;
    build(t, v);
    bool open = true;
    switch (key) {
    case AMUSANT_TOOLS_KEY_DOWN:
    case AMUSANT_TOOLS_KEY_UP:
        if (v->n_items == 1 && key == AMUSANT_TOOLS_KEY_DOWN) {
            do_act(t, v, v->items[0].act, v->items[0].arg, &open); /* one choice: both buttons take it */
        } else if (v->n_items > 1) {
            t->cursor = (uint8_t)((t->cursor + (key == AMUSANT_TOOLS_KEY_UP ? v->n_items - 1u : 1u)) % v->n_items);
        }
        break;
    case AMUSANT_TOOLS_KEY_SELECT:
        if (v->n_items) {
            do_act(t, v, v->items[t->cursor].act, v->items[t->cursor].arg, &open);
        }
        break;
    case AMUSANT_TOOLS_KEY_BACK:
        if (v->back != A_NONE) {
            do_act(t, v, v->back, 0, &open);
        }
        break;
    default:
        break; /* Left/Right: nothing to adjust here */
    }
    if (!open) {
        amusant_tools_close(t);
    }
    return open;
}

#if CONFIG_AMUSANT_IR_EXT_RX
#define EXT_LEARN_REPLY(t, r) || ((t)->op == AMUSANT_TOOLS_OP_LEARN && (r)->kind == AMUSANT_ACT_IR_LEARN_EXT)
#else
#define EXT_LEARN_REPLY(t, r)
#endif

void amusant_tools_ir_result(amusant_tools_t *t, const amusant_reply_t *r)
{
    if (!r || t->op_id == 0 || r->request_id != t->op_id ||
        !((t->op == AMUSANT_TOOLS_OP_LEARN && r->kind == AMUSANT_ACT_IR_LEARN) ||
          (t->op == AMUSANT_TOOLS_OP_SEND && r->kind == AMUSANT_ACT_IR_SEND) EXT_LEARN_REPLY(t, r))) {
        t->stale_dropped++;
        return;
    }
    amusant_tools_op_t op = t->op;
    amusant_tools_screen_t ret = t->working_return;
    end_op(t);
    if (op == AMUSANT_TOOLS_OP_LEARN) {
#if CONFIG_AMUSANT_IR_LEARN_LONG
        if (r->status == AMUSANT_OK && r->have_long) {
            t->have_preview = true;
            t->have_long_preview = true;
            t->long_preview = r->long_frame;
            t->preview_label[0] = '\0';
            refresh_store(t);
            go(t, AMUSANT_TOOLS_PREVIEW);
            return;
        }
#endif
        if (r->status == AMUSANT_OK && amusant_nec_frame_valid(&r->frame)) {
            t->preview = r->frame;
            t->have_preview = true;
            t->preview_label[0] = '\0'; /* a learned signal gets the store's default label */
            refresh_store(t);
            go(t, AMUSANT_TOOLS_PREVIEW);
        } else {
            amusant_status_t s = r->status == AMUSANT_OK ? AMUSANT_INVALID : r->status;
#if CONFIG_AMUSANT_IR_EXT_RX
            if (r->kind == AMUSANT_ACT_IR_LEARN_EXT && s == AMUSANT_UNSUPPORTED) {
                result(t, "Long frame", "Not supported", ret); /* a long frame was seen: task 24 */
                return;
            }
#endif
            result(t, amusant_tools_status_text(op, s), s == AMUSANT_DENIED ? "IR power off" : NULL, ret);
        }
        return;
    }
    /* Send: only the driver's result; the appliance is never observed. */
    const char *m2 = r->status == AMUSANT_SENT ? "Not checked" : r->status == AMUSANT_DENIED ? "IR power off" : NULL;
    result(t, amusant_tools_status_text(op, r->status), m2, ret);
}

void amusant_tools_store_result(amusant_tools_t *t, const amusant_store_job_result_t *res)
{
    if (!res) {
        return;
    }
    if (res->kind == AMUSANT_STORE_JOB_LOAD && t->load_requested && t->op_id != res->id) {
        refresh_store(t); /* the list shows what was loaded */
        return;
    }
    if (t->op != AMUSANT_TOOLS_OP_STORE || t->op_id == 0 || res->id != t->op_id) {
        t->stale_dropped++;
        return;
    }
    amusant_tools_screen_t ret_fail = t->working_return;
    end_op(t);
    refresh_store(t);
    if (res->status != AMUSANT_OK) {
        if (ret_fail == AMUSANT_TOOLS_PRESET_LIST) {
            drop_preview(t); /* a failed preset add leaves no pending frame; the owner picks again */
        }
        result(t, amusant_tools_status_text(AMUSANT_TOOLS_OP_STORE, res->status), NULL, ret_fail);
        return;
    }
    char line[AMUSANT_TOOLS_LINE_MAX + 1];
    const amusant_store_entry_t *e = entry(t, res->record);
    switch (res->kind) {
    case AMUSANT_STORE_JOB_SAVE:
        drop_preview(t);
        copy_trunc(line, AMUSANT_TOOLS_LINE_MAX, e ? e->label : "");
        result(t, "Saved as", line, AMUSANT_TOOLS_IR_LIST);
        break;
    case AMUSANT_STORE_JOB_DELETE:
        result(t, "Deleted", NULL, AMUSANT_TOOLS_IR_LIST);
        break;
    default:
        result(t, e && e->remote_allowed ? "Muse allowed" : "Muse off", NULL, AMUSANT_TOOLS_RECORD);
        break;
    }
}

void amusant_tools_tick(amusant_tools_t *t)
{
    if (t->op == AMUSANT_TOOLS_OP_NONE || now(t) - t->op_started_ms < t->op_limit_ms) {
        return;
    }
    /* No reply within the operation's own limit plus a grace period: retire it (a late reply is dropped). */
    amusant_tools_op_t op = t->op;
    if (op == AMUSANT_TOOLS_OP_LEARN) {
        t->port.ir_cancel(t->port.ctx, t->op_id);
    }
    amusant_tools_screen_t ret = t->working_return;
    end_op(t);
    if (ret == AMUSANT_TOOLS_PRESET_LIST) {
        drop_preview(t);
    }
    result(t, "No reply", op == AMUSANT_TOOLS_OP_STORE ? "Check list" : NULL, ret);
}

bool amusant_tools_busy(const amusant_tools_t *t)
{
    return t->op != AMUSANT_TOOLS_OP_NONE;
}

static void hint(char *dst, const char *s)
{
    copy_trunc(dst, AMUSANT_TOOLS_HINT_MAX, s ? s : "");
}

void amusant_tools_render(amusant_tools_t *t, amusant_tools_text_t *out)
{
    memset(out, 0, sizeof(*out));
    if (t->screen == AMUSANT_TOOLS_IR_LIST || t->screen == AMUSANT_TOOLS_RECORD ||
        t->screen == AMUSANT_TOOLS_PICK_REPLACE || t->screen == AMUSANT_TOOLS_PREVIEW || t->screen == AMUSANT_TOOLS_PRESET_LIST ||
        t->screen == AMUSANT_TOOLS_CONFIRM) {
        refresh_store(t);
    }
    view_t *v = &t->view;
    build(t, v);
    memcpy(out->title, v->title, sizeof(out->title));
    /* Info lines stay on top; the items scroll by whole lines around the cursor. */
    unsigned rows = AMUSANT_TOOLS_LINES - v->n_info;
    if (t->cursor < t->top) {
        t->top = t->cursor;
    } else if (t->cursor >= t->top + rows) {
        t->top = (uint8_t)(t->cursor - rows + 1u);
    }
    if (t->top + rows > v->n_items) {
        t->top = (uint8_t)(v->n_items > rows ? v->n_items - rows : 0);
    }
    size_t at = 0;
    const size_t cap = sizeof(out->body);
    for (unsigned i = 0; i < v->n_info; i++) {
        at += (size_t)snprintf(out->body + at, cap - at, "%s%s", at ? "\n" : "", v->info[i]);
    }
    for (unsigned i = t->top; i < v->n_items && i < t->top + rows; i++) {
        at += (size_t)snprintf(out->body + at, cap - at, "%s%s%s", at ? "\n" : "", i == t->cursor ? "> " : "  ",
                               v->items[i].text);
    }
    if (v->n_items == 0) {
        hint(out->down, "");
        hint(out->select, "");
    } else {
        hint(out->select, v->items[t->cursor].hint);
        hint(out->down, v->n_items == 1 ? v->items[0].hint : "Down");
    }
}

uint32_t amusant_tools_close(amusant_tools_t *t)
{
    if (t->op == AMUSANT_TOOLS_OP_LEARN) {
        t->port.ir_cancel(t->port.ctx, t->op_id); /* the IR service cleans up; its reply is dropped */
    }
    end_op(t); /* a send cannot be stopped once started and a store write completes; their results are dropped */
    drop_preview(t);
    go(t, AMUSANT_TOOLS_HOME);
    return t->next_id;
}

bool amusant_tools_preview(const amusant_tools_t *t, amusant_nec_frame_t *out)
{
    if (!t->have_preview) {
        return false;
    }
    *out = t->preview;
    return true;
}

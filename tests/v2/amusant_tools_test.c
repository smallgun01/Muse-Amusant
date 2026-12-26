/*
 * Host tests for the G1 task 5 Tools / IR screens (amusant_tools.c) driven
 * key by key, with the real store (amusant_store.c) on an in-memory
 * namespace. Build and run: python tests/v2/run_host_c_tests.py
 *
 * IR replies are built by the test in the broker's reply format (the broker
 * itself is covered by amusant_ir_test.c); store jobs run on the real store
 * when the test delivers them. No network, no hardware, no appliance.
 */
#include "amusant_tools.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures;
static int g_checks;
#define CHECK(cond)                                                                  \
    do {                                                                             \
        g_checks++;                                                                  \
        if (!(cond)) {                                                               \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            g_failures++;                                                            \
        }                                                                            \
    } while (0)

static uint32_t g_rng = 0x1234ABCDu;
static uint32_t rnd32(void)
{
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 17;
    g_rng ^= g_rng << 5;
    return g_rng;
}

/* ======================================================================= in-memory NVS namespace */

typedef struct {
    bool used;
    char key[4];
    uint8_t val[700];
    size_t len;
} fkey_t;
static fkey_t g_keys[4];
static bool g_erase_fails;

static fkey_t *fk(const char *key, bool create)
{
    for (int i = 0; i < 4; i++) {
        if (g_keys[i].used && !strcmp(g_keys[i].key, key)) {
            return &g_keys[i];
        }
    }
    for (int i = 0; create && i < 4; i++) {
        if (!g_keys[i].used) {
            memset(&g_keys[i], 0, sizeof(g_keys[i]));
            g_keys[i].used = true;
            snprintf(g_keys[i].key, sizeof(g_keys[i].key), "%s", key);
            return &g_keys[i];
        }
    }
    return NULL;
}

static amusant_status_t kv_get(void *c, const char *key, void *buf, size_t *len)
{
    (void)c;
    fkey_t *e = fk(key, false);
    if (!e) {
        return AMUSANT_NOT_FOUND;
    }
    if (e->len > *len) {
        return AMUSANT_INVALID;
    }
    memcpy(buf, e->val, e->len);
    *len = e->len;
    return AMUSANT_OK;
}
static amusant_status_t kv_set(void *c, const char *key, const void *buf, size_t len)
{
    (void)c;
    fkey_t *e = fk(key, true);
    memcpy(e->val, buf, len);
    e->len = len;
    return AMUSANT_OK;
}
static amusant_status_t kv_erase(void *c, const char *key)
{
    (void)c;
    if (g_erase_fails) {
        return AMUSANT_IO_ERROR;
    }
    fkey_t *e = fk(key, false);
    if (!e) {
        return AMUSANT_NOT_FOUND;
    }
    e->used = false;
    return AMUSANT_OK;
}
static amusant_status_t kv_commit(void *c)
{
    (void)c;
    return AMUSANT_OK;
}
static amusant_status_t kv_budget(void *c, size_t n)
{
    (void)c;
    return amusant_store_budget_ok(1386, n) ? AMUSANT_OK : AMUSANT_RESOURCE_LOW;
}
static amusant_status_t kv_used(void *c, size_t *n)
{
    (void)c;
    *n = 0;
    return AMUSANT_OK;
}
static bool lk(void *c)
{
    (void)c;
    return true;
}
static void ulk(void *c)
{
    (void)c;
}

static amusant_store_t g_store;

static void store_boot(bool clear)
{
    if (clear) {
        memset(g_keys, 0, sizeof(g_keys));
    }
    g_erase_fails = false;
    amusant_kv_port_t kv = {kv_get, kv_set, kv_erase, kv_commit, kv_budget, kv_used, NULL};
    amusant_store_init(&g_store, kv, (amusant_lock_port_t){lk, ulk, NULL}, (amusant_lock_port_t){lk, ulk, NULL});
}

/* ======================================================================= fake port */

typedef struct {
    amusant_tools_t *t;
    uint32_t now;
    /* IR */
    int submits, cancels;
    amusant_request_t last_req;
    bool req_pending;
    amusant_status_t submit_answer; /* PENDING, or an immediate rejection */
    uint32_t last_cancel;
    /* store */
    int jobs;
    amusant_store_job_t last_job;
    bool job_pending;
    amusant_tools_screen_t job_screen; /* the screen that submitted it */
    bool bad_job;                      /* a write without confirmation or from another source */
} fake_t;

static fake_t g_f;

static amusant_status_t p_submit(void *ctx, const amusant_request_t *req)
{
    fake_t *f = ctx;
    if (f->submit_answer != AMUSANT_PENDING) {
        return f->submit_answer;
    }
    CHECK(!f->req_pending); /* never more than one IR request outstanding */
    CHECK(req->source == AMUSANT_SRC_LOCAL_UI && req->done != NULL);
    if (req->kind == AMUSANT_ACT_IR_LEARN
#if CONFIG_AMUSANT_IR_EXT_RX
        || req->kind == AMUSANT_ACT_IR_LEARN_EXT /* the gate-on build (amusant_tools_ext_rx_test.c) adds "Learn (ext)" */
#endif
    ) {
        CHECK(f->t->screen == AMUSANT_TOOLS_IR_LIST); /* learn only from the list's "Learn new" */
        CHECK(req->arg.learn.timeout_ms == 10000u);
    } else {
        CHECK(req->arg.send.repeats == 0 && amusant_record_id_valid(req->arg.send.record_id));
    }
    f->submits++;
    f->last_req = *req;
    f->req_pending = true;
    return AMUSANT_PENDING;
}

static amusant_status_t p_cancel(void *ctx, uint32_t id)
{
    fake_t *f = ctx;
    f->cancels++;
    f->last_cancel = id;
    return AMUSANT_OK;
}

static amusant_status_t p_store_submit(void *ctx, const amusant_store_job_t *job)
{
    fake_t *f = ctx;
    if (f->job_pending) {
        return AMUSANT_BUSY;
    }
    if (job->kind != AMUSANT_STORE_JOB_LOAD) {
        if (!job->confirmed || job->source != AMUSANT_SRC_LOCAL_UI) {
            f->bad_job = true;
        }
        /* Local confirmation: a new save from the preview, every other write from a Yes. */
        bool ok_screen = (job->kind == AMUSANT_STORE_JOB_SAVE && job->record == 0)
                             ? f->t->screen == AMUSANT_TOOLS_PREVIEW
                             : f->t->screen == AMUSANT_TOOLS_CONFIRM;
        if (!ok_screen) {
            f->bad_job = true;
        }
    }
    f->jobs++;
    f->last_job = *job;
    f->job_pending = true;
    f->job_screen = f->t->screen;
    return AMUSANT_PENDING;
}

static size_t p_list(void *ctx, amusant_store_entry_t *out, size_t cap, amusant_store_state_t *state)
{
    (void)ctx;
    return amusant_store_list(&g_store, out, cap, state);
}

static uint32_t p_now(void *ctx)
{
    return ((fake_t *)ctx)->now;
}

static void p_done(void *ctx, const amusant_reply_t *r)
{
    (void)ctx;
    (void)r; /* the binding's mailbox; the test delivers replies itself */
}

static amusant_tools_t g_t;

static void open_tools(uint32_t first_id)
{
    memset(&g_f, 0, sizeof(g_f));
    g_f.t = &g_t;
    g_f.submit_answer = AMUSANT_PENDING;
    g_f.now = 1000;
    amusant_tools_port_t port = {p_submit, p_cancel, p_store_submit, p_list, p_now, p_done, NULL, &g_f, NULL, NULL};
    amusant_tools_open(&g_t, &port, first_id);
}

static void deliver_job(void)
{
    if (!g_f.job_pending) {
        return;
    }
    amusant_store_job_result_t res;
    amusant_store_run_job(&g_store, &g_f.last_job, &res);
    g_f.job_pending = false;
    amusant_tools_store_result(&g_t, &res);
}

static void reply(amusant_status_t st, const amusant_nec_frame_t *frame)
{
    amusant_reply_t r;
    memset(&r, 0, sizeof(r));
    r.request_id = g_f.last_req.id;
    r.kind = g_f.last_req.kind;
    r.source = AMUSANT_SRC_LOCAL_UI;
    r.status = st;
    if (frame) {
        r.frame = *frame;
    }
    g_f.req_pending = false;
    amusant_tools_ir_result(&g_t, &r);
}

static bool key(amusant_tools_key_t k)
{
    return amusant_tools_key(&g_t, k);
}

static amusant_tools_text_t g_txt;

/* Renders and checks the layout bounds; returns the body. */
static const char *render(void)
{
    amusant_tools_render(&g_t, &g_txt);
    CHECK(strlen(g_txt.title) <= AMUSANT_TOOLS_TITLE_MAX && g_txt.title[0]);
    CHECK(strlen(g_txt.down) <= AMUSANT_TOOLS_HINT_MAX && strlen(g_txt.select) <= AMUSANT_TOOLS_HINT_MAX);
    unsigned lines = 1, len = 0;
    for (const char *p = g_txt.body; *p; p++) {
        if (*p == '\n') {
            lines++;
            len = 0;
        } else {
            CHECK((unsigned char)*p >= 0x20);
            if (((unsigned char)*p & 0xC0) != 0x80) {
                len++; /* characters, not UTF-8 continuation bytes */
            }
            CHECK(len <= AMUSANT_TOOLS_LINE_MAX);
        }
    }
    CHECK(lines <= AMUSANT_TOOLS_LINES);
    return g_txt.body;
}

static bool shows(const char *s)
{
    return strstr(render(), s) != NULL;
}

static const amusant_nec_frame_t k_frame = {.address = 0x10, .command = 0x22, .variant = AMUSANT_NEC_STANDARD};

/* From HOME into the IR list with the store loaded. */
static void to_list(void)
{
    CHECK(g_t.screen == AMUSANT_TOOLS_HOME);
    key(AMUSANT_TOOLS_KEY_SELECT); /* IR remote */
    CHECK(g_t.screen == AMUSANT_TOOLS_IR_LIST);
    deliver_job(); /* the load */
}

/* Learn a frame and save it; ends on the list. */
static void learn_and_save(const amusant_nec_frame_t *f)
{
    CHECK(g_t.screen == AMUSANT_TOOLS_IR_LIST);
    g_t.cursor = 0;
    key(AMUSANT_TOOLS_KEY_SELECT); /* Learn new */
    CHECK(g_t.screen == AMUSANT_TOOLS_LEARNING);
    reply(AMUSANT_OK, f);
    CHECK(g_t.screen == AMUSANT_TOOLS_PREVIEW);
    key(AMUSANT_TOOLS_KEY_SELECT); /* Save */
    deliver_job();
    CHECK(g_t.screen == AMUSANT_TOOLS_RESULT && shows("Saved as"));
    key(AMUSANT_TOOLS_KEY_SELECT); /* OK */
    CHECK(g_t.screen == AMUSANT_TOOLS_IR_LIST);
}

/* ======================================================================= tests */

static void test_home_and_exit(void)
{
    store_boot(true);
    open_tools(1);
    CHECK(!strcmp(render(), "> IR remote\n  Exit") && !strcmp(g_txt.title, "TOOLS"));
    CHECK(!strcmp(g_txt.select, "Open") && !strcmp(g_txt.down, "Down"));
    CHECK(key(AMUSANT_TOOLS_KEY_DOWN) && !strcmp(render(), "  IR remote\n> Exit"));
    CHECK(key(AMUSANT_TOOLS_KEY_LEFT) && key(AMUSANT_TOOLS_KEY_RIGHT)); /* nothing to adjust */
    CHECK(!key(AMUSANT_TOOLS_KEY_SELECT));                              /* Exit */
    open_tools(1);
    CHECK(!key(AMUSANT_TOOLS_KEY_BACK)); /* Back on the first page exits too */
    CHECK(g_f.submits == 0 && g_f.jobs == 0);
}

static void test_learn_preview_save_send(void)
{
    store_boot(true);
    open_tools(1);
    to_list();
    CHECK(g_f.jobs == 1 && g_f.last_job.kind == AMUSANT_STORE_JOB_LOAD);
    CHECK(shows("No signals") && shows("> Learn new"));
    key(AMUSANT_TOOLS_KEY_SELECT);
    CHECK(g_t.screen == AMUSANT_TOOLS_LEARNING && g_f.last_req.kind == AMUSANT_ACT_IR_LEARN);
    CHECK(shows("10 s left") && !strcmp(g_txt.down, "Cancel") && !strcmp(g_txt.select, "Cancel"));
    g_f.now += 3500;
    CHECK(shows("7 s left") && amusant_tools_busy(&g_t));
    reply(AMUSANT_OK, &k_frame);
    CHECK(g_t.screen == AMUSANT_TOOLS_PREVIEW && shows("NEC standard") && shows("Tag "));
    CHECK(g_f.jobs == 1); /* nothing saved without the owner's Save */
    amusant_nec_frame_t pv;
    CHECK(amusant_tools_preview(&g_t, &pv) && pv.command == 0x22);
    /* Test send of the unsaved preview. */
    key(AMUSANT_TOOLS_KEY_DOWN);
    key(AMUSANT_TOOLS_KEY_SELECT);
    CHECK(g_t.screen == AMUSANT_TOOLS_WORKING && !strcmp(g_f.last_req.arg.send.record_id, AMUSANT_TOOLS_PREVIEW_ID));
    reply(AMUSANT_SENT, NULL);
    CHECK(shows("Sent") && shows("Not checked")); /* the driver's result, never the appliance's state */
    key(AMUSANT_TOOLS_KEY_SELECT);
    CHECK(g_t.screen == AMUSANT_TOOLS_PREVIEW);
    key(AMUSANT_TOOLS_KEY_SELECT); /* Save (cursor back on the first line) */
    CHECK(g_f.last_job.kind == AMUSANT_STORE_JOB_SAVE && g_f.last_job.confirmed && g_f.last_job.record == 0);
    CHECK(g_t.screen == AMUSANT_TOOLS_WORKING && shows("Saving..."));
    deliver_job();
    CHECK(shows("Saved as") && shows("IR 1") && !amusant_tools_preview(&g_t, &pv));
    key(AMUSANT_TOOLS_KEY_SELECT);
    CHECK(g_t.screen == AMUSANT_TOOLS_IR_LIST && shows("IR 1"));
    /* Open the record and send it. */
    key(AMUSANT_TOOLS_KEY_DOWN);
    key(AMUSANT_TOOLS_KEY_SELECT);
    CHECK(shows("Muse: off") && g_t.screen == AMUSANT_TOOLS_RECORD && !strcmp(g_txt.title, "IR 1"));
    key(AMUSANT_TOOLS_KEY_SELECT);
    CHECK(!strcmp(g_f.last_req.arg.send.record_id, "ir1") && g_f.last_req.kind == AMUSANT_ACT_IR_SEND);
    /* Presses while it runs are ignored (no second request, no stale edge replayed). */
    int submits = g_f.submits;
    key(AMUSANT_TOOLS_KEY_SELECT);
    key(AMUSANT_TOOLS_KEY_DOWN);
    key(AMUSANT_TOOLS_KEY_BACK);
    CHECK(g_f.submits == submits && g_t.screen == AMUSANT_TOOLS_WORKING);
    reply(AMUSANT_SENT, NULL);
    key(AMUSANT_TOOLS_KEY_SELECT);
    CHECK(g_t.screen == AMUSANT_TOOLS_RECORD);
    amusant_nec_frame_t got;
    CHECK(amusant_store_resolve(&g_store, "ir1", AMUSANT_SRC_LOCAL_UI, &got) == AMUSANT_OK && got.command == 0x22);
    CHECK(!g_f.bad_job);
}

static void test_confirmations(void)
{
    store_boot(true);
    open_tools(1);
    to_list();
    learn_and_save(&k_frame);
    key(AMUSANT_TOOLS_KEY_DOWN);
    key(AMUSANT_TOOLS_KEY_SELECT); /* IR 1 */
    /* Muse permission: Yes needed, No focused first. */
    key(AMUSANT_TOOLS_KEY_DOWN);
    key(AMUSANT_TOOLS_KEY_SELECT); /* Muse: allow */
    CHECK(g_t.screen == AMUSANT_TOOLS_CONFIRM && shows("Let Muse send") && shows("> No"));
    int jobs = g_f.jobs;
    key(AMUSANT_TOOLS_KEY_SELECT); /* No */
    CHECK(g_t.screen == AMUSANT_TOOLS_RECORD && g_f.jobs == jobs);
    key(AMUSANT_TOOLS_KEY_DOWN);
    key(AMUSANT_TOOLS_KEY_SELECT);
    key(AMUSANT_TOOLS_KEY_DOWN);
    key(AMUSANT_TOOLS_KEY_SELECT); /* Yes */
    CHECK(g_f.last_job.kind == AMUSANT_STORE_JOB_SET_REMOTE && g_f.last_job.remote_allowed);
    deliver_job();
    CHECK(shows("Muse allowed"));
    key(AMUSANT_TOOLS_KEY_SELECT);
    CHECK(g_t.screen == AMUSANT_TOOLS_RECORD && shows("Muse: allowed"));
    key(AMUSANT_TOOLS_KEY_BACK);
    CHECK(g_t.screen == AMUSANT_TOOLS_IR_LIST && shows("IR 1 M"));
    /* Delete: Back on the question is No. */
    key(AMUSANT_TOOLS_KEY_DOWN);
    key(AMUSANT_TOOLS_KEY_SELECT);
    key(AMUSANT_TOOLS_KEY_DOWN);
    key(AMUSANT_TOOLS_KEY_DOWN);
    key(AMUSANT_TOOLS_KEY_SELECT); /* Delete */
    CHECK(g_t.screen == AMUSANT_TOOLS_CONFIRM && shows("Delete") && shows("IR 1?"));
    jobs = g_f.jobs;
    key(AMUSANT_TOOLS_KEY_BACK);
    CHECK(g_t.screen == AMUSANT_TOOLS_RECORD && g_f.jobs == jobs);
    key(AMUSANT_TOOLS_KEY_SELECT); /* back on the record the cursor starts at Send */
    reply(AMUSANT_SENT, NULL);
    key(AMUSANT_TOOLS_KEY_SELECT);
    key(AMUSANT_TOOLS_KEY_DOWN);
    key(AMUSANT_TOOLS_KEY_DOWN);
    key(AMUSANT_TOOLS_KEY_SELECT); /* Delete */
    key(AMUSANT_TOOLS_KEY_DOWN);
    key(AMUSANT_TOOLS_KEY_SELECT); /* Yes */
    CHECK(g_f.last_job.kind == AMUSANT_STORE_JOB_DELETE && g_f.last_job.record == 1);
    deliver_job();
    key(AMUSANT_TOOLS_KEY_SELECT);
    CHECK(g_t.screen == AMUSANT_TOOLS_IR_LIST && shows("No signals"));
    CHECK(!g_f.bad_job);
}

static void test_full_store_replace(void)
{
    store_boot(true);
    open_tools(1);
    to_list();
    for (unsigned i = 0; i < AMUSANT_STORE_CAPACITY; i++) {
        amusant_nec_frame_t f = {.address = (uint16_t)i, .command = (uint8_t)(i + 1), .variant = AMUSANT_NEC_STANDARD};
        learn_and_save(&f);
    }
    render(); /* 18 items in 10 lines: the list scrolls */
    g_t.cursor = 0;
    key(AMUSANT_TOOLS_KEY_SELECT);
    reply(AMUSANT_OK, &k_frame);
    CHECK(shows("Store full") && shows("> Replace...") && !shows("Save"));
    key(AMUSANT_TOOLS_KEY_SELECT);
    CHECK(g_t.screen == AMUSANT_TOOLS_PICK_REPLACE);
    key(AMUSANT_TOOLS_KEY_DOWN);
    key(AMUSANT_TOOLS_KEY_DOWN);
    key(AMUSANT_TOOLS_KEY_SELECT); /* IR 3 */
    CHECK(g_t.screen == AMUSANT_TOOLS_CONFIRM && shows("Replace") && shows("IR 3?"));
    key(AMUSANT_TOOLS_KEY_DOWN);
    key(AMUSANT_TOOLS_KEY_SELECT);
    CHECK(g_f.last_job.kind == AMUSANT_STORE_JOB_SAVE && g_f.last_job.record == 3);
    deliver_job();
    CHECK(shows("IR 3"));
    amusant_nec_frame_t got;
    CHECK(amusant_store_resolve(&g_store, "ir3", AMUSANT_SRC_LOCAL_UI, &got) == AMUSANT_OK && got.command == 0x22);
    /* The list scrolls by whole lines and always shows the cursor. */
    key(AMUSANT_TOOLS_KEY_SELECT);
    for (int i = 0; i < 17; i++) {
        key(AMUSANT_TOOLS_KEY_DOWN);
        CHECK(strstr(render(), "> ") != NULL);
    }
    CHECK(shows("> Back"));
    CHECK(!g_f.bad_job);
}

static void test_cancel_stale_and_close(void)
{
    store_boot(true);
    open_tools(100);
    to_list();
    key(AMUSANT_TOOLS_KEY_SELECT);
    uint32_t learn_id = g_f.last_req.id;
    CHECK(learn_id >= 100);
    key(AMUSANT_TOOLS_KEY_DOWN); /* one choice: Down cancels as well */
    CHECK(g_f.cancels == 1 && g_f.last_cancel == learn_id && shows("Cancelling..."));
    key(AMUSANT_TOOLS_KEY_SELECT); /* nothing more to do while it cancels */
    CHECK(g_f.cancels == 1);
    /* A reply for another request is stale. */
    amusant_reply_t r = {.request_id = learn_id + 50, .kind = AMUSANT_ACT_IR_LEARN, .status = AMUSANT_OK, .frame = k_frame};
    amusant_tools_ir_result(&g_t, &r);
    CHECK(g_t.stale_dropped == 1 && g_t.screen == AMUSANT_TOOLS_LEARNING);
    reply(AMUSANT_CANCELLED, NULL);
    CHECK(shows("Cancelled") && !amusant_tools_busy(&g_t));
    r.request_id = learn_id; /* the same reply again: the operation is over */
    amusant_tools_ir_result(&g_t, &r);
    CHECK(g_t.stale_dropped == 2 && g_t.screen == AMUSANT_TOOLS_RESULT);
    key(AMUSANT_TOOLS_KEY_SELECT);
    /* Closing the menu during a learn cancels it; a late result is dropped. */
    key(AMUSANT_TOOLS_KEY_SELECT);
    learn_id = g_f.last_req.id;
    uint32_t next = amusant_tools_close(&g_t);
    CHECK(g_f.cancels == 2 && g_f.last_cancel == learn_id && next > learn_id);
    reply(AMUSANT_OK, &k_frame);
    CHECK(g_t.screen == AMUSANT_TOOLS_HOME && !amusant_tools_preview(&g_t, &(amusant_nec_frame_t){0}));
    /* Reopened: IDs continue, so an even later reply of the old session never matches. */
    open_tools(next);
    to_list();
    key(AMUSANT_TOOLS_KEY_SELECT);
    CHECK(g_f.last_req.id > learn_id);
    r.request_id = learn_id;
    amusant_tools_ir_result(&g_t, &r);
    CHECK(g_t.screen == AMUSANT_TOOLS_LEARNING);
    /* A store result from an old job is dropped too. */
    amusant_store_job_result_t sr = {.id = 1, .kind = AMUSANT_STORE_JOB_SAVE, .status = AMUSANT_OK, .record = 1};
    amusant_tools_store_result(&g_t, &sr);
    CHECK(g_t.screen == AMUSANT_TOOLS_LEARNING);
}

static void test_watchdog(void)
{
    store_boot(true);
    open_tools(1);
    to_list();
    key(AMUSANT_TOOLS_KEY_SELECT);
    uint32_t id = g_f.last_req.id;
    g_f.now += 17999;
    amusant_tools_tick(&g_t);
    CHECK(g_t.screen == AMUSANT_TOOLS_LEARNING);
    g_f.now += 2;
    amusant_tools_tick(&g_t);
    CHECK(shows("No reply") && g_f.last_cancel == id && !amusant_tools_busy(&g_t));
    reply(AMUSANT_OK, &k_frame); /* the lost reply, late */
    CHECK(g_t.screen == AMUSANT_TOOLS_RESULT);
}

static void test_errors_and_disabled(void)
{
    store_boot(true);
    open_tools(1);
    to_list();
    static const struct {
        amusant_status_t st;
        const char *m1, *m2;
    } learn[] = {
        {AMUSANT_PREEMPTED, "Audio busy", NULL}, {AMUSANT_DENIED, "Not allowed", "IR power off"},
        {AMUSANT_TIMEOUT, "No signal", NULL},    {AMUSANT_INVALID, "Not NEC", NULL},
        {AMUSANT_BUSY, "Busy, retry", NULL},     {AMUSANT_UNSUPPORTED, "IR is off", NULL},
    };
    for (size_t i = 0; i < sizeof(learn) / sizeof(learn[0]); i++) {
        g_t.cursor = 0;
        key(AMUSANT_TOOLS_KEY_SELECT);
        reply(learn[i].st, NULL);
        CHECK(shows(learn[i].m1) && (!learn[i].m2 || shows(learn[i].m2)));
        key(AMUSANT_TOOLS_KEY_SELECT);
        CHECK(g_t.screen == AMUSANT_TOOLS_IR_LIST);
    }
    /* A learn reply "ok" with an invalid frame is never previewed. */
    key(AMUSANT_TOOLS_KEY_SELECT);
    amusant_nec_frame_t bad = {.address = 0x1FF, .command = 1, .variant = AMUSANT_NEC_STANDARD};
    reply(AMUSANT_OK, &bad);
    CHECK(shows("Not NEC"));
    key(AMUSANT_TOOLS_KEY_SELECT);
    /* Feature disabled / busy at submit: an immediate answer, no operation left open. */
    g_f.submit_answer = AMUSANT_UNSUPPORTED;
    key(AMUSANT_TOOLS_KEY_SELECT);
    CHECK(shows("IR is off") && !amusant_tools_busy(&g_t));
    key(AMUSANT_TOOLS_KEY_SELECT);
    g_f.submit_answer = AMUSANT_RESOURCE_LOW;
    key(AMUSANT_TOOLS_KEY_SELECT);
    CHECK(shows("Low memory"));
    key(AMUSANT_TOOLS_KEY_SELECT);
    g_f.submit_answer = AMUSANT_PENDING;
    /* Store busy at Save: the preview stays for a retry. */
    key(AMUSANT_TOOLS_KEY_SELECT);
    reply(AMUSANT_OK, &k_frame);
    g_f.job_pending = true; /* the store task still runs another job */
    key(AMUSANT_TOOLS_KEY_SELECT);
    CHECK(shows("Busy, retry"));
    key(AMUSANT_TOOLS_KEY_SELECT);
    CHECK(g_t.screen == AMUSANT_TOOLS_PREVIEW);
    g_f.job_pending = false;
    /* Send of a record the store refuses (e.g. not found): no transmission claimed. */
    key(AMUSANT_TOOLS_KEY_DOWN);
    key(AMUSANT_TOOLS_KEY_SELECT);
    reply(AMUSANT_NOT_FOUND, NULL);
    CHECK(shows("Not found") && !shows("Sent"));
    /* Send of a long-frame reference this image cannot send (unknown id, or no encoder): UNSUPPORTED, shown as such. */
    key(AMUSANT_TOOLS_KEY_SELECT);
    CHECK(g_t.screen == AMUSANT_TOOLS_PREVIEW);
    key(AMUSANT_TOOLS_KEY_DOWN);
    key(AMUSANT_TOOLS_KEY_SELECT);
    reply(AMUSANT_UNSUPPORTED, NULL);
    CHECK(shows("Unsupported") && !shows("Sent") && !shows("IR is off"));
}

static void test_store_states_and_owner_wipe(void)
{
    store_boot(true);
    open_tools(1);
    key(AMUSANT_TOOLS_KEY_SELECT);
    CHECK(shows("Loading...")); /* before the load job ran */
    deliver_job();
    learn_and_save(&k_frame);
    /* Unpair/reset while the list shows: the store closes; the list and record go. */
    key(AMUSANT_TOOLS_KEY_DOWN);
    key(AMUSANT_TOOLS_KEY_SELECT); /* IR 1 */
    CHECK(g_t.screen == AMUSANT_TOOLS_RECORD);
    CHECK(amusant_store_owner_wipe(&g_store));
    CHECK(shows("Store locked") && g_t.screen == AMUSANT_TOOLS_IR_LIST && !shows("IR 1"));
    /* A save attempt after the wipe is refused by the store. */
    g_t.cursor = 0;
    key(AMUSANT_TOOLS_KEY_SELECT);
    reply(AMUSANT_OK, &k_frame);
    key(AMUSANT_TOOLS_KEY_SELECT);
    deliver_job();
    CHECK(shows("Not allowed"));
    /* Failed wipe: refused, too. */
    store_boot(true);
    amusant_store_load(&g_store);
    uint16_t id;
    CHECK(amusant_store_save(&g_store, AMUSANT_SRC_LOCAL_UI, true, &k_frame, 0, &id) == AMUSANT_OK);
    g_erase_fails = true;
    CHECK(!amusant_store_owner_wipe(&g_store));
    open_tools(1);
    key(AMUSANT_TOOLS_KEY_SELECT);
    CHECK(shows("Store locked"));
    /* Damaged store. */
    store_boot(true);
    fkey_t *a = fk("a", true);
    memset(a->val, 0x5A, 100);
    a->len = 100;
    open_tools(1);
    to_list();
    CHECK(shows("Store damaged"));
}

/* Property: random keys, replies, store results and clock steps never break the
 * layout bounds, never put two IR requests in flight, never write without the
 * local confirmation screen, and Exit always closes cleanly. */
static void test_random_property(void)
{
    for (int round = 0; round < 60; round++) {
        store_boot(true);
        open_tools(1 + (uint32_t)round * 1000u);
        bool open = true;
        for (int step = 0; step < 400 && open; step++) {
            uint32_t r = rnd32() % 100;
            if (r < 60) {
                static const amusant_tools_key_t keys[] = {AMUSANT_TOOLS_KEY_DOWN, AMUSANT_TOOLS_KEY_DOWN,
                                                           AMUSANT_TOOLS_KEY_SELECT, AMUSANT_TOOLS_KEY_SELECT,
                                                           AMUSANT_TOOLS_KEY_UP, AMUSANT_TOOLS_KEY_BACK,
                                                           AMUSANT_TOOLS_KEY_LEFT};
                amusant_tools_key_t k = keys[rnd32() % 7];
                if (k == AMUSANT_TOOLS_KEY_BACK && g_t.screen == AMUSANT_TOOLS_HOME && (rnd32() % 4)) {
                    k = AMUSANT_TOOLS_KEY_DOWN; /* stay in a while */
                }
                if (k == AMUSANT_TOOLS_KEY_SELECT && g_t.screen == AMUSANT_TOOLS_HOME && g_t.cursor == 1 &&
                    (rnd32() % 4)) {
                    k = AMUSANT_TOOLS_KEY_DOWN;
                }
                open = key(k);
            } else if (r < 75 && g_f.req_pending) {
                static const amusant_status_t sts[] = {AMUSANT_OK, AMUSANT_OK, AMUSANT_SENT, AMUSANT_TIMEOUT,
                                                       AMUSANT_CANCELLED, AMUSANT_PREEMPTED, AMUSANT_DENIED, AMUSANT_BUSY};
                amusant_nec_frame_t f = {.address = (uint16_t)(rnd32() & 0xFF), .command = (uint8_t)rnd32(),
                                         .variant = AMUSANT_NEC_STANDARD};
                amusant_status_t st = sts[rnd32() % 8];
                if (g_f.last_req.kind == AMUSANT_ACT_IR_SEND && st == AMUSANT_OK) {
                    st = AMUSANT_SENT;
                }
                reply(st, &f);
            } else if (r < 85) {
                deliver_job();
            } else if (r < 90 && g_f.req_pending) {
                /* A stale reply (wrong ID) at a random moment. */
                amusant_reply_t s = {.request_id = g_f.last_req.id + 7, .kind = g_f.last_req.kind, .status = AMUSANT_OK};
                amusant_tools_ir_result(&g_t, &s);
            } else {
                g_f.now += rnd32() % 4000;
                amusant_tools_tick(&g_t);
                if (!amusant_tools_busy(&g_t)) {
                    g_f.req_pending = false; /* the watchdog retired it (its late reply is dropped) */
                }
            }
            if (open) {
                render();
            }
            CHECK(g_t.screen < AMUSANT_TOOLS_SCREEN_COUNT_);
            CHECK(!g_f.bad_job);
        }
        if (open) {
            amusant_tools_close(&g_t);
        }
        CHECK(!amusant_tools_busy(&g_t));
    }
}

/* ---- the local Muse opt-in row (task 6) ---- */
static bool g_muse_on;
static int g_muse_sets;
static bool p_muse_get(void *ctx)
{
    (void)ctx;
    return g_muse_on;
}
static void p_muse_set(void *ctx, bool on)
{
    (void)ctx;
    g_muse_on = on;
    g_muse_sets++;
}

static void test_muse_optin(void)
{
    /* no Muse row without the gate's port functions */
    open_tools(1);
    CHECK(key(AMUSANT_TOOLS_KEY_SELECT)); /* IR remote */
    CHECK(!shows("Muse"));
    /* with them */
    memset(&g_f, 0, sizeof(g_f));
    g_f.t = &g_t;
    g_f.submit_answer = AMUSANT_PENDING;
    g_f.now = 1000;
    amusant_tools_port_t port = {p_submit, p_cancel, p_store_submit, p_list, p_now, p_done, NULL, &g_f, p_muse_get, p_muse_set};
    g_muse_on = false;
    g_muse_sets = 0;
    amusant_tools_open(&g_t, &port, 1);
    CHECK(key(AMUSANT_TOOLS_KEY_SELECT));
    CHECK(shows("Learn new") && shows("Muse: off"));
    CHECK(key(AMUSANT_TOOLS_KEY_DOWN)); /* cursor on the Muse row */
    CHECK(key(AMUSANT_TOOLS_KEY_SELECT));
    CHECK(g_t.screen == AMUSANT_TOOLS_CONFIRM && g_muse_sets == 0 && !g_muse_on); /* asks first */
    CHECK(shows("Let Muse use") && shows("off at boot"));
    CHECK(key(AMUSANT_TOOLS_KEY_SELECT)); /* "No" has focus: a double press never confirms */
    CHECK(g_t.screen == AMUSANT_TOOLS_IR_LIST && !g_muse_on && g_muse_sets == 0);
    CHECK(key(AMUSANT_TOOLS_KEY_DOWN));
    CHECK(g_t.cursor == 1 || g_t.cursor == 2); /* moved off or around; re-find the row */
    g_t.cursor = 1;
    CHECK(key(AMUSANT_TOOLS_KEY_SELECT));
    CHECK(g_t.screen == AMUSANT_TOOLS_CONFIRM);
    CHECK(key(AMUSANT_TOOLS_KEY_DOWN)); /* Yes */
    CHECK(key(AMUSANT_TOOLS_KEY_SELECT));
    CHECK(g_muse_on && g_muse_sets == 1 && g_t.screen == AMUSANT_TOOLS_IR_LIST && shows("Muse: ON"));
    g_t.cursor = 1;
    CHECK(key(AMUSANT_TOOLS_KEY_SELECT)); /* turning it off never asks */
    CHECK(!g_muse_on && g_muse_sets == 2 && g_t.screen == AMUSANT_TOOLS_IR_LIST && shows("Muse: off"));
    /* Back on the confirmation also declines */
    g_t.cursor = 1;
    CHECK(key(AMUSANT_TOOLS_KEY_SELECT));
    CHECK(key(AMUSANT_TOOLS_KEY_BACK));
    CHECK(!g_muse_on && g_t.screen == AMUSANT_TOOLS_IR_LIST);
    (void)render();
}

int main(void)
{
    test_home_and_exit();
    test_learn_preview_save_send();
    test_confirmations();
    test_full_store_replace();
    test_cancel_stale_and_close();
    test_watchdog();
    test_errors_and_disabled();
    test_store_states_and_owner_wipe();
    test_random_property();
    test_muse_optin();
    printf("sizeof: store %u B, tools %u B, store image %u B\n", (unsigned)sizeof(amusant_store_t),
           (unsigned)sizeof(amusant_tools_t), (unsigned)AMUSANT_STORE_IMAGE_BYTES);
    printf("amusant_tools_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}

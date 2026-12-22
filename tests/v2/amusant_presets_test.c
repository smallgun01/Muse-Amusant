/*
 * Host tests for the curated IR transmit presets (amusant_ir_presets.c) and the "Add preset" flow of the Tools pages
 * (amusant_tools.c built with CONFIG_AMUSANT_IR_PRESETS, which tests/v2/run_host_c_tests.py defines for this test
 * only), on the real store (amusant_store.c) with an in-memory namespace that can be made to fail.
 * Build and run: python tests/v2/run_host_c_tests.py
 *
 * Covers: table validity, NEC encoding of every entry, the picker (cancel, confirm, "No" focused first), creation
 * through the store commit path with failure injection, the full-store replace rule, Muse permission off by default,
 * and that the record sends through the same IR request as any other. No hardware, no appliance.
 */
#include "amusant_ir_long.h"
#include "amusant_ir_presets.h"
#include "amusant_tools.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if !CONFIG_AMUSANT_IR_PRESETS
#error "this test needs -DCONFIG_AMUSANT_IR_PRESETS=1 (run_host_c_tests.py adds it)"
#endif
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
/* ======================================================================= in-memory NVS namespace */
typedef struct {
    bool used;
    char key[4];
    uint8_t val[700];
    size_t len;
} fkey_t;
static fkey_t g_keys[4];
static int g_kv_sets, g_kv_commits;
static bool g_fail_set, g_fail_commit;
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
    g_kv_sets++;
    if (g_fail_set) {
        return AMUSANT_IO_ERROR;
    }
    fkey_t *e = fk(key, true);
    if (!e) {
        return AMUSANT_RESOURCE_LOW;
    }
    memcpy(e->val, buf, len);
    e->len = len;
    return AMUSANT_OK;
}
static amusant_status_t kv_erase(void *c, const char *key)
{
    (void)c;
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
    g_kv_commits++;
    return g_fail_commit ? AMUSANT_IO_ERROR : AMUSANT_OK;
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
static void store_boot(void)
{
    memset(g_keys, 0, sizeof(g_keys));
    g_kv_sets = g_kv_commits = 0;
    g_fail_set = g_fail_commit = false;
    amusant_kv_port_t kv = {kv_get, kv_set, kv_erase, kv_commit, kv_budget, kv_used, NULL};
    amusant_store_init(&g_store, kv, (amusant_lock_port_t){lk, ulk, NULL}, (amusant_lock_port_t){lk, ulk, NULL});
    CHECK(amusant_store_load(&g_store) == AMUSANT_OK);
}
/* ======================================================================= fake port */
typedef struct {
    uint32_t now;
    int submits;
    amusant_request_t last_req;
    int jobs;
    amusant_store_job_t last_job;
    bool job_pending;
    bool bad_job; /* a write that is not confirmed, not local, or not from a confirmation screen */
} fake_t;
static fake_t g_f;
static amusant_tools_t g_t;
static amusant_status_t p_submit(void *ctx, const amusant_request_t *req)
{
    fake_t *f = ctx;
    CHECK(req->source == AMUSANT_SRC_LOCAL_UI);
    f->submits++;
    f->last_req = *req;
    return AMUSANT_PENDING;
}
static amusant_status_t p_cancel(void *ctx, uint32_t id)
{
    (void)ctx;
    (void)id;
    return AMUSANT_OK;
}
static amusant_status_t p_store_submit(void *ctx, const amusant_store_job_t *job)
{
    fake_t *f = ctx;
    if (f->job_pending) {
        return AMUSANT_BUSY;
    }
    if (job->kind != AMUSANT_STORE_JOB_LOAD) {
        if (!job->confirmed || job->source != AMUSANT_SRC_LOCAL_UI || g_t.screen != AMUSANT_TOOLS_CONFIRM) {
            f->bad_job = true; /* a preset is only written from the owner's Yes */
        }
    }
    f->jobs++;
    f->last_job = *job;
    f->job_pending = true;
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
    (void)r;
}
static void open_tools(void)
{
    memset(&g_f, 0, sizeof(g_f));
    g_f.now = 1000;
    amusant_tools_port_t port = {p_submit, p_cancel, p_store_submit, p_list, p_now, p_done, NULL, &g_f, NULL, NULL};
    amusant_tools_open(&g_t, &port, 1);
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
static bool key(amusant_tools_key_t k)
{
    return amusant_tools_key(&g_t, k);
}
static amusant_tools_text_t g_txt;
static const char *render(void)
{
    amusant_tools_render(&g_t, &g_txt);
    unsigned len = 0, lines = 1;
    for (const char *p = g_txt.body; *p; p++) {
        if (*p == '\n') {
            lines++;
            len = 0;
        } else if (((unsigned char)*p & 0xC0) != 0x80) {
            CHECK(++len <= AMUSANT_TOOLS_LINE_MAX);
        }
    }
    CHECK(lines <= AMUSANT_TOOLS_LINES);
    return g_txt.body;
}
static bool shows(const char *s)
{
    return strstr(render(), s) != NULL;
}
/* Moves the cursor onto the line "> <text>" with Down and returns whether it got there. */
static bool focus(const char *text)
{
    char want[64];
    snprintf(want, sizeof(want), "> %s", text);
    for (int i = 0; i < 24; i++) {
        const char *b = render();
        const char *at = strstr(b, want);
        if (at && (at == b || at[-1] == '\n') && (at[strlen(want)] == '\n' || at[strlen(want)] == '\0')) {
            return true;
        }
        key(AMUSANT_TOOLS_KEY_DOWN);
    }
    return false;
}
static bool pick(const char *text)
{
    bool ok = focus(text);
    key(AMUSANT_TOOLS_KEY_SELECT);
    return ok;
}
static void to_list(void)
{
    key(AMUSANT_TOOLS_KEY_SELECT); /* IR remote */
    CHECK(g_t.screen == AMUSANT_TOOLS_IR_LIST);
    deliver_job(); /* the load */
}
static void to_presets(void)
{
    CHECK(g_t.screen == AMUSANT_TOOLS_IR_LIST);
    CHECK(pick("Add preset"));
    CHECK(g_t.screen == AMUSANT_TOOLS_PRESET_LIST);
}
static const amusant_store_record_t *rec_by_label(const char *label)
{
    for (unsigned i = 0; i < g_store.img.count; i++) {
        if (!strcmp(g_store.img.rec[i].label, label)) {
            return &g_store.img.rec[i];
        }
    }
    return NULL;
}
/* ======================================================================= tests */
static void test_table(void)
{
    size_t n = amusant_preset_count();
    CHECK(n >= 2 && n <= AMUSANT_PRESET_MAX);
    CHECK(amusant_preset_get(n) == NULL && amusant_preset_get((size_t)-1) == NULL);
    amusant_nec_frame_t junk = {.address = 0x1234, .command = 0x56, .variant = 9}, f = junk;
    CHECK(!amusant_preset_frame(n, &f) && !memcmp(&f, &junk, sizeof(f))); /* untouched on failure */
    CHECK(!amusant_preset_frame(0, NULL));
    for (size_t i = 0; i < n; i++) {
        const amusant_preset_t *p = amusant_preset_get(i);
        CHECK(p && p->id && p->label && p->source && p->id[0] && p->source[0]);
        CHECK(strlen(p->label) >= 1 && strlen(p->label) <= 9 /* fits the list line with the " M" mark */);
        CHECK(strlen(p->label) <= AMUSANT_STORE_LABEL_MAX && amusant_store_label_valid(p->label));
        for (const char *c = p->label; *c; c++) {
            CHECK((unsigned char)*c >= 0x20 && (unsigned char)*c < 0x7F); /* ASCII */
        }
        for (const char *c = p->id; *c; c++) {
            CHECK((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '_');
        }
        for (size_t j = 0; j < i; j++) {
            const amusant_preset_t *q = amusant_preset_get(j);
            CHECK(strcmp(p->id, q->id) != 0 && strcmp(p->label, q->label) != 0);
        }
        if (p->long_proto) {
            /* A long-frame entry yields only a reference to a built-in frame, never bytes or a NEC frame. */
            amusant_nec_frame_t g;
            CHECK(amusant_preset_frame(i, &g) && amusant_frame_is_long_ref(&g) && !amusant_nec_frame_valid(&g));
            CHECK(g.address == (uint16_t)(p->long_proto << 8 | p->long_id) && amusant_long_find(g.address) != NULL);
            continue;
        }
        CHECK(p->variant == AMUSANT_NEC_STANDARD || p->variant == AMUSANT_NEC_EXTENDED);
        /* The frame is canonical and encodes as 34 pulse pairs that decode back to it. */
        amusant_nec_frame_t g;
        CHECK(amusant_preset_frame(i, &g) && amusant_nec_frame_valid(&g));
        CHECK(g.address == p->address && g.command == p->command && g.variant == p->variant);
        amusant_ir_pulse_t pulses[AMUSANT_NEC_FRAME_PAIRS];
        CHECK(amusant_nec_encode_pulses(&g, pulses, AMUSANT_NEC_FRAME_PAIRS) == AMUSANT_NEC_FRAME_PAIRS);
        amusant_nec_frame_t back;
        CHECK(amusant_nec_decode(pulses, AMUSANT_NEC_FRAME_PAIRS, &back) == AMUSANT_NEC_OK);
        CHECK(back.address == g.address && back.command == g.command && back.variant == g.variant);
        uint32_t words[AMUSANT_IR_TX_MAX_WORDS];
        int w = amusant_nec_build_tx(&g, 0, words, AMUSANT_IR_TX_MAX_WORDS);
        CHECK(w >= (int)AMUSANT_NEC_FRAME_PAIRS && w <= (int)AMUSANT_IR_TX_MAX_WORDS);
    }
    /* The values the docs name (docs/v2/ir-tx-presets.md). */
    CHECK(n == 6);
    amusant_nec_frame_t a;
    CHECK(amusant_preset_frame(0, &a) && !strcmp(amusant_preset_get(0)->label, "IR TEST") &&
          a.variant == AMUSANT_NEC_STANDARD && a.address == 0 && a.command == 0);
    /* TV POWER: NEC standard 0x24/0x16; on air 24 DB 16 E9, LSB first. */
    CHECK(amusant_preset_frame(1, &a) && !strcmp(amusant_preset_get(1)->label, "TV POWER") &&
          !strcmp(amusant_preset_get(1)->id, "infocus_power") && a.variant == AMUSANT_NEC_STANDARD && a.address == 0x24 &&
          a.command == 0x16);
    amusant_ir_pulse_t pl[AMUSANT_NEC_FRAME_PAIRS];
    CHECK(amusant_nec_encode_pulses(&a, pl, AMUSANT_NEC_FRAME_PAIRS) == AMUSANT_NEC_FRAME_PAIRS);
    const uint32_t want_bits = 0xE916DB24u;
    CHECK(pl[0].mark_us == 9000 && pl[0].space_us == 4500 && pl[33].mark_us == 560);
    for (unsigned i = 0; i < 32; i++) {
        CHECK(pl[1 + i].mark_us == 560 && pl[1 + i].space_us == (((want_bits >> i) & 1u) ? 1690u : 560u));
    }
    CHECK(amusant_preset_frame(2, &a) && !strcmp(amusant_preset_get(2)->label, "AC ON") && amusant_frame_is_long_ref(&a) &&
          a.address == 0x0101);
    CHECK(amusant_preset_frame(3, &a) && !strcmp(amusant_preset_get(3)->label, "AC OFF") && amusant_frame_is_long_ref(&a) &&
          a.address == 0x0102);
    /* extended 0xBD00 is irdb device 0, subdevice 189. */
    CHECK(amusant_preset_frame(4, &a) && !strcmp(amusant_preset_get(4)->label, "AOC POWER") &&
          a.variant == AMUSANT_NEC_EXTENDED && a.address == 0xBD00 && a.command == 1);
    CHECK(amusant_preset_frame(5, &a) && !strcmp(amusant_preset_get(5)->label, "AOC MUTE") && a.address == 0xBD00 &&
          a.command == 4);
}
static void test_store_labeled_save(void)
{
    store_boot();
    amusant_nec_frame_t f = {.address = 0x10, .command = 0x22, .variant = AMUSANT_NEC_STANDARD};
    uint16_t id = 0;
    int sets = g_kv_sets;
    /* A bad label or an unconfirmed write touches nothing. */
    char long_label[AMUSANT_STORE_LABEL_MAX + 2];
    memset(long_label, 'x', sizeof(long_label));
    long_label[sizeof(long_label) - 1] = '\0';
    CHECK(amusant_store_save_labeled(&g_store, AMUSANT_SRC_LOCAL_UI, true, &f, "", 0, &id) == AMUSANT_INVALID);
    CHECK(amusant_store_save_labeled(&g_store, AMUSANT_SRC_LOCAL_UI, true, &f, "a\nb", 0, &id) == AMUSANT_INVALID);
    CHECK(amusant_store_save_labeled(&g_store, AMUSANT_SRC_LOCAL_UI, true, &f, long_label, 0, &id) == AMUSANT_INVALID);
    CHECK(amusant_store_save_labeled(&g_store, AMUSANT_SRC_MUSE, true, &f, "OK", 0, &id) == AMUSANT_DENIED);
    CHECK(amusant_store_save_labeled(&g_store, AMUSANT_SRC_LOCAL_UI, false, &f, "OK", 0, &id) == AMUSANT_DENIED);
    CHECK(g_kv_sets == sets && g_store.img.count == 0);
    CHECK(amusant_store_save_labeled(&g_store, AMUSANT_SRC_LOCAL_UI, true, &f, "NAMED", 0, &id) == AMUSANT_OK && id == 1);
    CHECK(amusant_store_save(&g_store, AMUSANT_SRC_LOCAL_UI, true, &f, 0, &id) == AMUSANT_OK && id == 2);
    CHECK(!strcmp(g_store.img.rec[0].label, "NAMED") && !strcmp(g_store.img.rec[1].label, "IR 2")); /* NULL: default */
    /* The label survives a reload (it is in the committed image) and the record is not Muse-allowed. */
    amusant_store_encode(&g_store.img, g_store.buf);
    amusant_store_image_t img;
    CHECK(amusant_store_decode(g_store.buf, AMUSANT_STORE_IMAGE_BYTES, &img) == AMUSANT_OK);
    CHECK(!strcmp(img.rec[0].label, "NAMED") && !img.rec[0].remote_allowed);
}
static void test_add_preset_flow(void)
{
    store_boot();
    open_tools();
    to_list();
    const int base = g_f.jobs; /* the store is already loaded: no load job */
    CHECK(shows("> Learn new") && shows("Add preset"));
    to_presets();
    (void)render();
    CHECK(!strcmp(g_txt.title, "PRESETS") && shows("IR TEST") && shows("TV POWER") && shows("AC ON") && shows("AC OFF"));
    CHECK(focus("AOC MUTE") && shows("Back")); /* six entries + Back: the list scrolls */
    key(AMUSANT_TOOLS_KEY_BACK);
    to_presets();
    /* Cancel at the confirmation: "No" has focus, so a double press never adds. */
    CHECK(pick("AOC POWER"));
    CHECK(g_t.screen == AMUSANT_TOOLS_CONFIRM && shows("Add preset") && shows("AOC POWER?") && shows("> No"));
    CHECK(g_f.jobs == base); /* picking writes nothing */
    key(AMUSANT_TOOLS_KEY_SELECT); /* No */
    CHECK(g_t.screen == AMUSANT_TOOLS_PRESET_LIST && g_f.jobs == base && g_store.img.count == 0);
    CHECK(pick("AOC POWER") && key(AMUSANT_TOOLS_KEY_BACK)); /* Back declines too */
    CHECK(g_t.screen == AMUSANT_TOOLS_PRESET_LIST && g_f.jobs == base);
    CHECK(pick("Back") && g_t.screen == AMUSANT_TOOLS_IR_LIST && g_f.jobs == base);
    /* Confirm: one save job, labeled, local and confirmed, then the record exists with Muse off. */
    to_presets();
    CHECK(pick("AOC POWER") && pick("Yes"));
    CHECK(g_t.screen == AMUSANT_TOOLS_WORKING && g_f.jobs == base + 1 && !g_f.bad_job);
    CHECK(g_f.last_job.kind == AMUSANT_STORE_JOB_SAVE && g_f.last_job.record == 0 &&
          !strcmp(g_f.last_job.label, "AOC POWER") && g_f.last_job.frame.address == 0xBD00 &&
          g_f.last_job.frame.command == 1 && g_f.last_job.frame.variant == AMUSANT_NEC_EXTENDED);
    deliver_job();
    CHECK(g_t.screen == AMUSANT_TOOLS_RESULT && shows("Saved as") && shows("AOC POWER"));
    key(AMUSANT_TOOLS_KEY_SELECT); /* OK */
    CHECK(g_t.screen == AMUSANT_TOOLS_IR_LIST && shows("AOC POWER") && !shows("AOC POWER M"));
    const amusant_store_record_t *r = rec_by_label("AOC POWER");
    CHECK(r && !r->remote_allowed && r->frame.address == 0xBD00 && r->frame.command == 1);
    amusant_nec_frame_t out;
    char id[AMUSANT_RECORD_ID_MAX + 1];
    amusant_store_format_id(r ? r->id : 0, id);
    CHECK(amusant_store_resolve(&g_store, id, AMUSANT_SRC_LOCAL_UI, &out) == AMUSANT_OK && out.address == 0xBD00);
    CHECK(amusant_store_resolve(&g_store, id, AMUSANT_SRC_MUSE, &out) != AMUSANT_OK); /* Muse permission default off */
    /* Test send works as for a learned record: Open the record, Send. */
    CHECK(pick("AOC POWER") && g_t.screen == AMUSANT_TOOLS_RECORD && shows("Muse: off"));
    int submits = g_f.submits;
    CHECK(pick("Send") && g_f.submits == submits + 1 && g_f.last_req.kind == AMUSANT_ACT_IR_SEND);
    CHECK(!strcmp(g_f.last_req.arg.send.record_id, id) && g_f.last_req.arg.send.repeats == 0);
    /* A learned signal after a preset keeps the store's default label (no stale preset label). */
    amusant_nec_frame_t f = {.address = 0x10, .command = 0x22, .variant = AMUSANT_NEC_STANDARD};
    uint16_t lid = 0;
    CHECK(amusant_store_save(&g_store, AMUSANT_SRC_LOCAL_UI, true, &f, 0, &lid) == AMUSANT_OK);
    CHECK(rec_by_label("IR 2") != NULL);
}
/* A long-frame preset becomes a reference record: created through the same store path, reloaded from the image,
 * resolved to the reference (never bytes), and sent through the same IR request; the built-in table turns it into the
 * generator's bytes. */
static void test_long_preset_record(void)
{
    store_boot();
    open_tools();
    to_list();
    const int base = g_f.jobs;
    to_presets();
    CHECK(pick("AC OFF") && g_t.screen == AMUSANT_TOOLS_CONFIRM && shows("AC OFF?") && shows("(Muse off)"));
    CHECK(pick("Yes") && g_f.jobs == base + 1 && !g_f.bad_job);
    CHECK(g_f.last_job.kind == AMUSANT_STORE_JOB_SAVE && !strcmp(g_f.last_job.label, "AC OFF") &&
          amusant_frame_is_long_ref(&g_f.last_job.frame) && g_f.last_job.frame.address == 0x0102);
    deliver_job();
    CHECK(g_t.screen == AMUSANT_TOOLS_RESULT && shows("Saved as") && shows("AC OFF"));
    key(AMUSANT_TOOLS_KEY_SELECT);
    to_presets();
    CHECK(pick("AC ON") && pick("Yes"));
    deliver_job();
    key(AMUSANT_TOOLS_KEY_SELECT);
    const amusant_store_record_t *off = rec_by_label("AC OFF"), *on = rec_by_label("AC ON");
    CHECK(off && on && !off->remote_allowed && !on->remote_allowed);
    CHECK(off && off->frame.variant == AMUSANT_FRAME_LONG_REF && off->frame.address == 0x0102 && off->frame.command == 0);
    /* The list shows the record kind, not bytes. */
    amusant_store_entry_t ent[AMUSANT_STORE_CAPACITY];
    CHECK(amusant_store_list(&g_store, ent, AMUSANT_STORE_CAPACITY, NULL) == 2 && ent[0].variant == AMUSANT_FRAME_LONG_REF);
    /* The record is a reference: same 36-byte record size, the image size (NVS budget) is unchanged. */
    CHECK(AMUSANT_STORE_RECORD_BYTES == 36u && AMUSANT_STORE_IMAGE_BYTES == 596u);
    /* Reload: a fresh store reads the committed image back with the references intact. */
    static amusant_store_t st2;
    amusant_kv_port_t kv = {kv_get, kv_set, kv_erase, kv_commit, kv_budget, kv_used, NULL};
    amusant_store_init(&st2, kv, (amusant_lock_port_t){lk, ulk, NULL}, (amusant_lock_port_t){lk, ulk, NULL});
    CHECK(amusant_store_load(&st2) == AMUSANT_OK && st2.img.count == 2);
    char id[AMUSANT_RECORD_ID_MAX + 1];
    amusant_store_format_id(off ? off->id : 0, id);
    amusant_nec_frame_t out;
    CHECK(amusant_store_resolve(&st2, id, AMUSANT_SRC_LOCAL_UI, &out) == AMUSANT_OK && amusant_frame_is_long_ref(&out));
    CHECK(amusant_store_resolve(&st2, id, AMUSANT_SRC_MUSE, &out) == AMUSANT_DENIED); /* Muse permission default off */
    /* Owner allows it: Muse may send the stored record (by ID only). */
    CHECK(amusant_store_set_remote(&st2, AMUSANT_SRC_LOCAL_UI, true, off ? off->id : 0, true) == AMUSANT_OK);
    CHECK(amusant_store_resolve(&st2, id, AMUSANT_SRC_MUSE, &out) == AMUSANT_OK && out.address == 0x0102);
    /* Send resolves to the generator's bytes (power-off flag clear at byte 27 bit 4). */
    const amusant_long_frame_t *lf = amusant_long_find(out.address);
    CHECK(lf && lf->bytes[27] == 0xE1 && lf->bytes[28] == 0x1E && lf->bytes[0] == 0x01 && lf->bytes[42] == 0xFF);
    CHECK(amusant_long_find(on ? on->frame.address : 0)->bytes[27] == 0xF1);
    /* Test send from the record page uses the ordinary IR request. */
    CHECK(pick("AC OFF") && g_t.screen == AMUSANT_TOOLS_RECORD);
    int submits = g_f.submits;
    CHECK(pick("Send") && g_f.submits == submits + 1 && g_f.last_req.kind == AMUSANT_ACT_IR_SEND &&
          g_f.last_req.arg.send.repeats == 0);
    /* A malformed reference is refused by the store (no port call) and a damaged one fails the image decode. */
    amusant_nec_frame_t bad = amusant_frame_make_long_ref(AMUSANT_LONG_PROTO_HITACHI_AC344, 0);
    int sets = g_kv_sets;
    CHECK(amusant_store_save(&g_store, AMUSANT_SRC_LOCAL_UI, true, &bad, 0, NULL) == AMUSANT_INVALID && g_kv_sets == sets);
    amusant_store_encode(&g_store.img, g_store.buf);
    g_store.buf[AMUSANT_STORE_HEADER_BYTES + 7] = 7; /* record 0 variant byte: unknown kind */
    amusant_store_image_t img;
    CHECK(amusant_store_decode(g_store.buf, AMUSANT_STORE_IMAGE_BYTES, &img) == AMUSANT_INVALID);
}
static void test_failure_injection(void)
{
    store_boot();
    open_tools();
    to_list();
    amusant_nec_frame_t f = {.address = 0x10, .command = 0x22, .variant = AMUSANT_NEC_STANDARD};
    CHECK(amusant_store_save(&g_store, AMUSANT_SRC_LOCAL_UI, true, &f, 0, NULL) == AMUSANT_OK);
    uint32_t gen = g_store.img.generation;
    for (int m = 0; m < 2; m++) {
        g_fail_set = (m == 0);
        g_fail_commit = (m == 1);
        to_presets();
        CHECK(pick("IR TEST") && pick("Yes"));
        deliver_job();
        CHECK(g_t.screen == AMUSANT_TOOLS_RESULT && shows("Write failed")); /* the store reports; nothing half-written */
        CHECK(g_store.img.count == 1 && g_store.img.generation == gen && rec_by_label("IR TEST") == NULL);
        CHECK(amusant_store_state(&g_store) == AMUSANT_STORE_READY);
        key(AMUSANT_TOOLS_KEY_SELECT); /* OK: back to the picker, no pending frame */
        CHECK(g_t.screen == AMUSANT_TOOLS_PRESET_LIST);
        amusant_nec_frame_t pv;
        CHECK(!amusant_tools_preview(&g_t, &pv));
        CHECK(pick("Back") && g_t.screen == AMUSANT_TOOLS_IR_LIST);
    }
    /* Retry once the fault is gone: the preset is added. */
    g_fail_set = g_fail_commit = false;
    to_presets();
    CHECK(pick("IR TEST") && pick("Yes"));
    deliver_job();
    CHECK(g_t.screen == AMUSANT_TOOLS_RESULT && shows("Saved as") && g_store.img.count == 2);
    CHECK(rec_by_label("IR TEST") != NULL && g_store.img.generation == gen + 1);
    /* Lost reply: the watchdog ends the operation and drops the pending frame. */
    key(AMUSANT_TOOLS_KEY_SELECT);
    to_presets();
    CHECK(pick("AOC MUTE") && pick("Yes") && g_t.screen == AMUSANT_TOOLS_WORKING);
    g_f.now += 20000;
    amusant_tools_tick(&g_t);
    CHECK(g_t.screen == AMUSANT_TOOLS_RESULT && shows("No reply") && !amusant_tools_busy(&g_t));
    amusant_nec_frame_t pv;
    CHECK(!amusant_tools_preview(&g_t, &pv));
    key(AMUSANT_TOOLS_KEY_SELECT);
    CHECK(g_t.screen == AMUSANT_TOOLS_PRESET_LIST);
}
static void test_full_store_replace(void)
{
    store_boot();
    open_tools();
    amusant_nec_frame_t f = {.address = 0x10, .command = 0x22, .variant = AMUSANT_NEC_STANDARD};
    for (unsigned i = 0; i < AMUSANT_STORE_CAPACITY; i++) {
        f.command = (uint8_t)(i + 1);
        CHECK(amusant_store_save(&g_store, AMUSANT_SRC_LOCAL_UI, true, &f, 0, NULL) == AMUSANT_OK);
    }
    CHECK(amusant_store_set_remote(&g_store, AMUSANT_SRC_LOCAL_UI, true, 3, true) == AMUSANT_OK);
    to_list();
    int jobs = g_f.jobs;
    to_presets();
    /* Full: Yes does not write; it asks which record to replace, as a learned signal does. */
    CHECK(pick("AOC POWER") && pick("Yes"));
    CHECK(g_t.screen == AMUSANT_TOOLS_PICK_REPLACE && g_f.jobs == jobs && g_store.img.count == AMUSANT_STORE_CAPACITY);
    CHECK(pick("Cancel") && g_t.screen == AMUSANT_TOOLS_PREVIEW && g_f.jobs == jobs); /* nothing replaced */
    CHECK(pick("Discard") && g_t.screen == AMUSANT_TOOLS_IR_LIST && g_f.jobs == jobs);
    to_presets();
    CHECK(pick("AOC POWER") && pick("Yes") && g_t.screen == AMUSANT_TOOLS_PICK_REPLACE);
    CHECK(pick("IR 3") && g_t.screen == AMUSANT_TOOLS_CONFIRM && shows("Replace") && shows("IR 3?"));
    CHECK(pick("No") && g_t.screen == AMUSANT_TOOLS_PREVIEW && g_f.jobs == jobs);
    CHECK(pick("Replace...") && pick("IR 3") && pick("Yes"));
    CHECK(g_f.jobs == jobs + 1 && !g_f.bad_job && g_f.last_job.record == 3 && !strcmp(g_f.last_job.label, "AOC POWER"));
    deliver_job();
    CHECK(g_t.screen == AMUSANT_TOOLS_RESULT && shows("Saved as") && shows("AOC POWER"));
    CHECK(g_store.img.count == AMUSANT_STORE_CAPACITY && rec_by_label("IR 3") == NULL);
    const amusant_store_record_t *r = rec_by_label("AOC POWER");
    CHECK(r && r->id == 3 && r->frame.address == 0xBD00 && !r->remote_allowed); /* same ID; permission cleared */
}
static void test_select_only_never_writes(void)
{
    /* Select pressed over and over (a double press, a stuck key) walks picker -> confirmation -> "No" and back, and
     * never adds anything: "No" has the focus on every confirmation. */
    store_boot();
    open_tools();
    to_list();
    to_presets();
    int jobs = g_f.jobs;
    for (int i = 0; i < 30; i++) {
        key(AMUSANT_TOOLS_KEY_SELECT);
        CHECK(g_t.screen == AMUSANT_TOOLS_CONFIRM || g_t.screen == AMUSANT_TOOLS_PRESET_LIST);
    }
    CHECK(g_f.jobs == jobs && !g_f.bad_job && g_store.img.count == 0);
}
int main(void)
{
    test_table();
    test_store_labeled_save();
    test_add_preset_flow();
    test_long_preset_record();
    test_failure_injection();
    test_full_store_replace();
    test_select_only_never_writes();
    printf("amusant_presets_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}

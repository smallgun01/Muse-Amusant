/*
 * Host tests for the G1 task 5 learned IR signal store (amusant_store.c).
 * Build and run: python tests/v2/run_host_c_tests.py
 *
 * The store is the real code; only its key-value and lock ports are fakes:
 * an in-memory namespace that can fail or corrupt any write, erase or read
 * (power loss, NVS full, read-back mismatch). Randomized cases use a
 * fixed-seed xorshift generator so failures are reproducible. Signals are
 * synthetic NEC frames, not household codes; labels are the store's own
 * defaults ("IR <n>").
 */
#include "amusant_store.h"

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

static uint32_t g_rng = 0x9E3779B9u;
static uint32_t rnd32(void)
{
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 17;
    g_rng ^= g_rng << 5;
    return g_rng;
}

/* ======================================================================= fakes */

#define FKEYS 4
#define FVAL 700

typedef struct {
    bool used;
    char key[4];
    uint8_t val[FVAL];
    size_t len;
} fkey_t;

enum { FAIL_NONE = 0, FAIL_NOTHING, FAIL_TRUNCATED, FAIL_GARBAGE, FAIL_AFTER_WRITE, FAIL_FULL };

typedef struct {
    fkey_t k[FKEYS];
    int sets, gets, erases, commits, budgets;
    int fail_set_at;   /* the n-th set from now (1-based) fails; 0 none */
    int fail_mode;
    bool fail_set_key_w; /* the tombstone write fails (NVS full) */
    bool corrupt_readback;
    bool fail_erase;
    bool fail_get;
    size_t avail;      /* NVS entries available (budget) */
    uint8_t upstream[64]; /* another owner's data in the same partition: never touched */
} fkv_t;

static fkey_t *fk_find(fkv_t *f, const char *key)
{
    for (int i = 0; i < FKEYS; i++) {
        if (f->k[i].used && !strcmp(f->k[i].key, key)) {
            return &f->k[i];
        }
    }
    return NULL;
}

static fkey_t *fk_put(fkv_t *f, const char *key)
{
    fkey_t *e = fk_find(f, key);
    for (int i = 0; !e && i < FKEYS; i++) {
        if (!f->k[i].used) {
            e = &f->k[i];
            memset(e, 0, sizeof(*e));
            e->used = true;
            snprintf(e->key, sizeof(e->key), "%s", key);
        }
    }
    return e;
}

static amusant_status_t f_get(void *ctx, const char *key, void *buf, size_t *len)
{
    fkv_t *f = ctx;
    f->gets++;
    if (f->fail_get) {
        return AMUSANT_IO_ERROR;
    }
    fkey_t *e = fk_find(f, key);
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

static amusant_status_t f_set(void *ctx, const char *key, const void *buf, size_t len)
{
    fkv_t *f = ctx;
    f->sets++;
    if (f->fail_set_key_w && !strcmp(key, AMUSANT_STORE_KEY_WIPE)) {
        return AMUSANT_RESOURCE_LOW;
    }
    if (f->fail_set_at && --f->fail_set_at == 0) {
        fkey_t *e;
        switch (f->fail_mode) {
        case FAIL_TRUNCATED: /* power lost mid-write: part of the new value */
            e = fk_put(f, key);
            e->len = 1 + rnd32() % (len - 1);
            memcpy(e->val, buf, e->len);
            return AMUSANT_IO_ERROR;
        case FAIL_GARBAGE:
            e = fk_put(f, key);
            e->len = len;
            for (size_t i = 0; i < len; i++) {
                e->val[i] = (uint8_t)rnd32();
            }
            return AMUSANT_IO_ERROR;
        case FAIL_AFTER_WRITE: /* written, but the call reports failure */
            e = fk_put(f, key);
            e->len = len;
            memcpy(e->val, buf, len);
            return AMUSANT_IO_ERROR;
        case FAIL_FULL:
            return AMUSANT_RESOURCE_LOW;
        default:
            return AMUSANT_IO_ERROR;
        }
    }
    fkey_t *e = fk_put(f, key);
    if (!e || len > FVAL) {
        return AMUSANT_RESOURCE_LOW;
    }
    e->len = len;
    memcpy(e->val, buf, len);
    if (f->corrupt_readback && len > 20) {
        e->val[20] ^= 0x40; /* silent bit flip: only the read-back sees it */
    }
    return AMUSANT_OK;
}

static amusant_status_t f_erase(void *ctx, const char *key)
{
    fkv_t *f = ctx;
    f->erases++;
    if (f->fail_erase) {
        return AMUSANT_IO_ERROR;
    }
    fkey_t *e = fk_find(f, key);
    if (!e) {
        return AMUSANT_NOT_FOUND;
    }
    e->used = false;
    return AMUSANT_OK;
}

static amusant_status_t f_commit(void *ctx)
{
    ((fkv_t *)ctx)->commits++;
    return AMUSANT_OK;
}

static amusant_status_t f_budget(void *ctx, size_t entries)
{
    fkv_t *f = ctx;
    f->budgets++;
    return amusant_store_budget_ok(f->avail, entries) ? AMUSANT_OK : AMUSANT_RESOURCE_LOW;
}

static amusant_status_t f_used(void *ctx, size_t *n)
{
    fkv_t *f = ctx;
    *n = 0;
    for (int i = 0; i < FKEYS; i++) {
        *n += f->k[i].used ? 1u + (f->k[i].len + 31u) / 32u : 0u;
    }
    return AMUSANT_OK;
}

typedef struct {
    bool fail;
    int depth;
} flock_t;

static bool l_lock(void *ctx)
{
    flock_t *l = ctx;
    if (l->fail) {
        return false;
    }
    l->depth++;
    return true;
}

static void l_unlock(void *ctx)
{
    ((flock_t *)ctx)->depth--;
}

static fkv_t g_kv;
static flock_t g_ram, g_io;

static void fresh_kv(fkv_t *f)
{
    memset(f, 0, sizeof(*f));
    f->avail = 1386; /* 11 of 12 pages' entries (one page kept free by NVS) */
    for (int i = 0; i < 64; i++) {
        f->upstream[i] = (uint8_t)(i * 37 + 11);
    }
}

static bool upstream_untouched(const fkv_t *f)
{
    for (int i = 0; i < 64; i++) {
        if (f->upstream[i] != (uint8_t)(i * 37 + 11)) {
            return false;
        }
    }
    return true;
}

static void boot(amusant_store_t *st, fkv_t *f)
{
    amusant_kv_port_t kv = {f_get, f_set, f_erase, f_commit, f_budget, f_used, f};
    memset(&g_ram, 0, sizeof(g_ram));
    memset(&g_io, 0, sizeof(g_io));
    amusant_store_init(st, kv, (amusant_lock_port_t){l_lock, l_unlock, &g_ram}, (amusant_lock_port_t){l_lock, l_unlock, &g_io});
}

static amusant_nec_frame_t frame_n(uint32_t n)
{
    amusant_nec_frame_t f = {.address = (uint16_t)(n & 0xFF), .command = (uint8_t)(n * 7u + 1u), .variant = AMUSANT_NEC_STANDARD};
    if (n & 1u) {
        f.variant = AMUSANT_NEC_EXTENDED;
        f.address = (uint16_t)(0x1200u + n); /* high byte 0x12.. is never the inverse of the low byte here */
        if ((uint8_t)(f.address >> 8) == (uint8_t)~(uint8_t)f.address) {
            f.address ^= 0x0100u;
        }
    }
    return f;
}

static bool frame_eq(const amusant_nec_frame_t *a, const amusant_nec_frame_t *b)
{
    return a->address == b->address && a->command == b->command && a->variant == b->variant;
}

static bool image_eq(const amusant_store_image_t *a, const amusant_store_image_t *b)
{
    if (a->count != b->count || a->next_id != b->next_id) {
        return false;
    }
    for (unsigned i = 0; i < a->count; i++) {
        const amusant_store_record_t *x = &a->rec[i], *y = &b->rec[i];
        if (x->id != y->id || x->remote_allowed != y->remote_allowed || !frame_eq(&x->frame, &y->frame) ||
            strcmp(x->label, y->label)) {
            return false;
        }
    }
    return true;
}

static amusant_store_t g_st, g_st2;

/* ======================================================================= tests */

static void test_bounds(void)
{
    CHECK(AMUSANT_STORE_IMAGE_BYTES == 596u);
    CHECK(AMUSANT_STORE_RECORD_BYTES <= 128u); /* design: <= 128 serialized bytes per record */
    CHECK(amusant_store_nvs_entries(AMUSANT_STORE_IMAGE_BYTES) == 22u);
    /* Two slots + namespace + tombstone: the store's whole NVS footprint. */
    CHECK(2u * amusant_store_nvs_entries(AMUSANT_STORE_IMAGE_BYTES) + 2u <= 46u);
    CHECK(amusant_store_budget_ok(1386, 22));
    CHECK(amusant_store_budget_ok(148, 22));
    CHECK(!amusant_store_budget_ok(147, 22)); /* one page (126 entries) stays for upstream */
    CHECK(!amusant_store_budget_ok(20, 22));
    CHECK(amusant_store_budget_ok(400, 22) && !amusant_store_budget_ok(400, 201)); /* half of what was available */
}

static void test_ids_and_labels(void)
{
    char buf[AMUSANT_RECORD_ID_MAX + 1];
    CHECK(amusant_store_parse_id("ir1") == 1 && amusant_store_parse_id("ir65535") == 65535);
    const char *bad[] = {"ir0", "ir01", "ir65536", "IR1", "ir", "ir1a", "bench", "preview", "ir-1", "", "ir1234567"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK(amusant_store_parse_id(bad[i]) == 0);
    }
    CHECK(amusant_store_parse_id(NULL) == 0);
    for (uint32_t id = 1; id <= 65535; id += 97) {
        amusant_store_format_id((uint16_t)id, buf);
        CHECK(amusant_store_parse_id(buf) == id && amusant_record_id_valid(buf));
    }
    CHECK(amusant_store_label_valid("IR 1") && amusant_store_label_valid("Ch\xc3\xa9") &&
          amusant_store_label_valid("\xe9\x9b\xbb\xe8\xa6\x96"));
    CHECK(amusant_store_label_valid("123456789012345678901234"));   /* 24 bytes */
    CHECK(!amusant_store_label_valid(NULL));
    CHECK(amusant_store_label_valid("ab\0\xff"));                    /* embedded NUL ends the label before the bad byte */
    CHECK(!amusant_store_label_valid("\0abc"));                      /* NUL first: empty */
    CHECK(!amusant_store_label_valid("1234567890123456789012345")); /* 25 */
    CHECK(!amusant_store_label_valid("") && !amusant_store_label_valid("a\tb") && !amusant_store_label_valid("\x7f"));
    CHECK(!amusant_store_label_valid("\xc0\xaf") && !amusant_store_label_valid("\xed\xa0\x80") &&
          !amusant_store_label_valid("\xe9\x9b") && !amusant_store_label_valid("\xc2\x85") &&
          !amusant_store_label_valid("\xf4\x90\x80\x80"));
}

/* Property: encode/decode round-trip; any single changed byte is never accepted. */
static void test_codec_property(void)
{
    uint8_t buf[AMUSANT_STORE_IMAGE_BYTES];
    for (int i = 0; i < 300; i++) {
        amusant_store_image_t a, b;
        memset(&a, 0, sizeof(a));
        a.count = (uint8_t)(rnd32() % (AMUSANT_STORE_CAPACITY + 1));
        a.next_id = (uint16_t)(a.count + 1 + rnd32() % 1000);
        a.generation = 1 + rnd32() % 100000;
        for (unsigned k = 0; k < a.count; k++) {
            a.rec[k].id = (uint16_t)(k + 1);
            a.rec[k].remote_allowed = rnd32() & 1;
            a.rec[k].frame = frame_n(rnd32());
            snprintf(a.rec[k].label, sizeof(a.rec[k].label), "IR %u", k + 1);
        }
        amusant_store_encode(&a, buf);
        CHECK(amusant_store_decode(buf, sizeof(buf), &b) == AMUSANT_OK && image_eq(&a, &b) &&
              a.generation == b.generation);
        size_t at = rnd32() % sizeof(buf);
        uint8_t flip = (uint8_t)(1u + rnd32() % 255u);
        buf[at] ^= flip;
        CHECK(amusant_store_decode(buf, sizeof(buf), &b) != AMUSANT_OK);
        buf[at] ^= flip;
        CHECK(amusant_store_decode(buf, sizeof(buf) - 1, &b) == AMUSANT_INVALID); /* wrong length */
    }
    /* A newer schema is recognized and never read. */
    amusant_store_image_t e = {.generation = 1, .next_id = 1};
    amusant_store_encode(&e, buf);
    buf[4] = AMUSANT_STORE_SCHEMA + 1;
    amusant_store_image_t out;
    CHECK(amusant_store_decode(buf, sizeof(buf), &out) == AMUSANT_UNSUPPORTED);
}

static void test_save_reload_and_slots(void)
{
    fresh_kv(&g_kv);
    boot(&g_st, &g_kv);
    CHECK(amusant_store_state(&g_st) == AMUSANT_STORE_UNLOADED);
    CHECK(amusant_store_load(&g_st) == AMUSANT_OK && amusant_store_state(&g_st) == AMUSANT_STORE_READY);
    CHECK(g_kv.sets == 0); /* loading an empty store writes nothing (no namespace is created) */
    uint16_t id = 0;
    for (uint32_t n = 1; n <= 3; n++) {
        amusant_nec_frame_t f = frame_n(n);
        CHECK(amusant_store_save(&g_st, AMUSANT_SRC_LOCAL_UI, true, &f, 0, &id) == AMUSANT_OK && id == n);
    }
    CHECK(fk_find(&g_kv, "a") && fk_find(&g_kv, "b")); /* gen 1 a, 2 b, 3 a */
    CHECK(g_st.slot == 0 && g_st.img.generation == 3);
    amusant_store_entry_t list[AMUSANT_STORE_CAPACITY];
    amusant_store_state_t s;
    CHECK(amusant_store_list(&g_st, list, AMUSANT_STORE_CAPACITY, &s) == 3 && s == AMUSANT_STORE_READY);
    CHECK(!strcmp(list[2].label, "IR 3") && !list[2].remote_allowed);
    /* Reboot: the same records. */
    boot(&g_st2, &g_kv);
    CHECK(amusant_store_load(&g_st2) == AMUSANT_OK && image_eq(&g_st.img, &g_st2.img));
    amusant_nec_frame_t got;
    amusant_nec_frame_t want = frame_n(2);
    CHECK(amusant_store_resolve(&g_st2, "ir2", AMUSANT_SRC_LOCAL_UI, &got) == AMUSANT_OK && frame_eq(&got, &want));
    CHECK(g_ram.depth == 0 && g_io.depth == 0);
}

static void test_full_overwrite_delete(void)
{
    fresh_kv(&g_kv);
    boot(&g_st, &g_kv);
    amusant_store_load(&g_st);
    uint16_t id;
    for (uint32_t n = 1; n <= AMUSANT_STORE_CAPACITY; n++) {
        amusant_nec_frame_t f = frame_n(n);
        CHECK(amusant_store_save(&g_st, AMUSANT_SRC_LOCAL_UI, true, &f, 0, &id) == AMUSANT_OK);
    }
    int sets = g_kv.sets;
    amusant_nec_frame_t f17 = frame_n(17);
    CHECK(amusant_store_save(&g_st, AMUSANT_SRC_LOCAL_UI, true, &f17, 0, &id) == AMUSANT_RESOURCE_LOW);
    CHECK(g_kv.sets == sets); /* full: nothing written */
    CHECK(amusant_store_set_remote(&g_st, AMUSANT_SRC_LOCAL_UI, true, 5, true) == AMUSANT_OK);
    amusant_nec_frame_t got;
    CHECK(amusant_store_resolve(&g_st, "ir5", AMUSANT_SRC_MUSE, &got) == AMUSANT_OK);
    /* Overwrite keeps the ID and clears the Muse permission. */
    CHECK(amusant_store_save(&g_st, AMUSANT_SRC_LOCAL_UI, true, &f17, 5, &id) == AMUSANT_OK && id == 5);
    CHECK(amusant_store_resolve(&g_st, "ir5", AMUSANT_SRC_LOCAL_UI, &got) == AMUSANT_OK && frame_eq(&got, &f17));
    CHECK(amusant_store_resolve(&g_st, "ir5", AMUSANT_SRC_MUSE, &got) == AMUSANT_DENIED);
    amusant_nec_frame_t f4 = frame_n(4);
    CHECK(amusant_store_resolve(&g_st, "ir4", AMUSANT_SRC_LOCAL_UI, &got) == AMUSANT_OK && frame_eq(&got, &f4));
    CHECK(amusant_store_save(&g_st, AMUSANT_SRC_LOCAL_UI, true, &f17, 99, &id) == AMUSANT_NOT_FOUND);
    /* Delete, then a new save gets a new ID (no reuse before a wipe). */
    CHECK(amusant_store_delete(&g_st, AMUSANT_SRC_LOCAL_UI, true, 2) == AMUSANT_OK);
    CHECK(amusant_store_resolve(&g_st, "ir2", AMUSANT_SRC_LOCAL_UI, &got) == AMUSANT_NOT_FOUND);
    CHECK(amusant_store_delete(&g_st, AMUSANT_SRC_LOCAL_UI, true, 2) == AMUSANT_NOT_FOUND);
    CHECK(amusant_store_save(&g_st, AMUSANT_SRC_LOCAL_UI, true, &f17, 0, &id) == AMUSANT_OK && id == 17);
    boot(&g_st2, &g_kv);
    CHECK(amusant_store_load(&g_st2) == AMUSANT_OK && image_eq(&g_st.img, &g_st2.img));
    CHECK(upstream_untouched(&g_kv));
}

static void test_policy(void)
{
    fresh_kv(&g_kv);
    boot(&g_st, &g_kv);
    amusant_store_load(&g_st);
    amusant_nec_frame_t f = frame_n(1), bad = {.address = 0x1FF, .command = 1, .variant = AMUSANT_NEC_STANDARD};
    uint16_t id;
    const amusant_source_t others[] = {AMUSANT_SRC_MUSE, AMUSANT_SRC_BENCH, AMUSANT_SRC_LOCAL_RULE};
    for (size_t i = 0; i < 3; i++) {
        CHECK(amusant_store_save(&g_st, others[i], true, &f, 0, &id) == AMUSANT_DENIED);
    }
    CHECK(amusant_store_save(&g_st, AMUSANT_SRC_LOCAL_UI, false, &f, 0, &id) == AMUSANT_DENIED); /* no confirmation */
    CHECK(g_kv.sets == 0 && g_kv.budgets == 0);
    CHECK(amusant_store_save(&g_st, AMUSANT_SRC_LOCAL_UI, true, &bad, 0, &id) == AMUSANT_INVALID);
    CHECK(amusant_store_save(&g_st, AMUSANT_SRC_LOCAL_UI, true, &f, 0, &id) == AMUSANT_OK);
    CHECK(amusant_store_set_remote(&g_st, AMUSANT_SRC_MUSE, true, id, true) == AMUSANT_DENIED); /* never remotely */
    CHECK(amusant_store_delete(&g_st, AMUSANT_SRC_MUSE, true, id) == AMUSANT_DENIED);
    CHECK(amusant_store_delete(&g_st, AMUSANT_SRC_LOCAL_UI, false, id) == AMUSANT_DENIED);
    amusant_nec_frame_t got;
    CHECK(amusant_store_resolve(&g_st, "ir1", AMUSANT_SRC_MUSE, &got) == AMUSANT_DENIED); /* default off */
    CHECK(amusant_store_resolve(&g_st, "ir1", AMUSANT_SRC_BENCH, &got) == AMUSANT_DENIED);
    CHECK(amusant_store_resolve(&g_st, "ir1", AMUSANT_SRC_LOCAL_RULE, &got) == AMUSANT_DENIED);
    CHECK(amusant_store_resolve(&g_st, "bench", AMUSANT_SRC_LOCAL_UI, &got) == AMUSANT_NOT_FOUND);
    CHECK(amusant_store_resolve(&g_st, "preview", AMUSANT_SRC_LOCAL_UI, &got) == AMUSANT_NOT_FOUND);
    CHECK(amusant_store_set_remote(&g_st, AMUSANT_SRC_LOCAL_UI, true, id, true) == AMUSANT_OK);
    CHECK(amusant_store_resolve(&g_st, "ir1", AMUSANT_SRC_MUSE, &got) == AMUSANT_OK);
    int sets = g_kv.sets;
    CHECK(amusant_store_set_remote(&g_st, AMUSANT_SRC_LOCAL_UI, true, id, true) == AMUSANT_OK && g_kv.sets == sets);
    /* Unloaded store: nothing resolves. */
    boot(&g_st2, &g_kv);
    CHECK(amusant_store_resolve(&g_st2, "ir1", AMUSANT_SRC_LOCAL_UI, &got) == AMUSANT_UNAVAILABLE);
    /* Lock timeouts fail closed. */
    g_ram.fail = true;
    CHECK(amusant_store_resolve(&g_st, "ir1", AMUSANT_SRC_LOCAL_UI, &got) == AMUSANT_BUSY);
    g_ram.fail = false;
    g_io.fail = true;
    CHECK(amusant_store_save(&g_st, AMUSANT_SRC_LOCAL_UI, true, &f, 0, &id) == AMUSANT_BUSY);
    g_io.fail = false;
}

static void test_budget_refusal(void)
{
    fresh_kv(&g_kv);
    boot(&g_st, &g_kv);
    amusant_store_load(&g_st);
    amusant_nec_frame_t f = frame_n(3);
    uint16_t id;
    g_kv.avail = 140; /* less than one page + this write */
    CHECK(amusant_store_save(&g_st, AMUSANT_SRC_LOCAL_UI, true, &f, 0, &id) == AMUSANT_RESOURCE_LOW);
    CHECK(g_kv.sets == 0 && g_st.stats.budget_refused == 1);
    g_kv.avail = 1000;
    CHECK(amusant_store_save(&g_st, AMUSANT_SRC_LOCAL_UI, true, &f, 0, &id) == AMUSANT_OK);
}

static void test_corrupt_slots(void)
{
    fresh_kv(&g_kv);
    boot(&g_st, &g_kv);
    amusant_store_load(&g_st);
    uint16_t id;
    amusant_nec_frame_t f1 = frame_n(1), f2 = frame_n(2);
    amusant_store_save(&g_st, AMUSANT_SRC_LOCAL_UI, true, &f1, 0, &id); /* gen 1 in a */
    amusant_store_save(&g_st, AMUSANT_SRC_LOCAL_UI, true, &f2, 0, &id); /* gen 2 in b */
    fk_find(&g_kv, "b")->val[100] ^= 0x01;
    boot(&g_st2, &g_kv);
    CHECK(amusant_store_load(&g_st2) == AMUSANT_OK && g_st2.img.count == 1 && g_st2.slot == 0);
    CHECK(g_st2.stats.slot_invalid == 1);
    /* The next commit goes to the damaged slot, never over the only good one. */
    uint8_t a_before[AMUSANT_STORE_IMAGE_BYTES];
    memcpy(a_before, fk_find(&g_kv, "a")->val, sizeof(a_before));
    CHECK(amusant_store_save(&g_st2, AMUSANT_SRC_LOCAL_UI, true, &f2, 0, &id) == AMUSANT_OK && id == 2);
    CHECK(!memcmp(a_before, fk_find(&g_kv, "a")->val, sizeof(a_before)) && g_st2.slot == 1);
    /* Both damaged: nothing usable, nothing resolves; a new save starts afresh. */
    fk_find(&g_kv, "a")->val[30] ^= 0x10;
    fk_find(&g_kv, "b")->len = 10;
    boot(&g_st, &g_kv);
    CHECK(amusant_store_load(&g_st) == AMUSANT_INVALID && amusant_store_state(&g_st) == AMUSANT_STORE_DAMAGED);
    amusant_store_entry_t list[AMUSANT_STORE_CAPACITY];
    amusant_store_state_t s;
    amusant_nec_frame_t got;
    CHECK(amusant_store_list(&g_st, list, AMUSANT_STORE_CAPACITY, &s) == 0 && s == AMUSANT_STORE_DAMAGED);
    CHECK(amusant_store_resolve(&g_st, "ir1", AMUSANT_SRC_LOCAL_UI, &got) == AMUSANT_UNAVAILABLE);
    CHECK(amusant_store_delete(&g_st, AMUSANT_SRC_LOCAL_UI, true, 1) == AMUSANT_NOT_FOUND);
    CHECK(amusant_store_save(&g_st, AMUSANT_SRC_LOCAL_UI, true, &f1, 0, &id) == AMUSANT_OK && id == 1);
    boot(&g_st2, &g_kv);
    CHECK(amusant_store_load(&g_st2) == AMUSANT_OK && g_st2.img.count == 1);
    /* An oversized value under our key is damage, not a read error. */
    fk_find(&g_kv, "a")->len = FVAL;
    boot(&g_st2, &g_kv);
    CHECK(amusant_store_load(&g_st2) == AMUSANT_INVALID);
    CHECK(upstream_untouched(&g_kv));
}

static void test_newer_schema_untouched(void)
{
    fresh_kv(&g_kv);
    uint8_t buf[AMUSANT_STORE_IMAGE_BYTES];
    amusant_store_image_t e = {.generation = 9, .next_id = 1};
    amusant_store_encode(&e, buf);
    buf[4] = 2;
    fkey_t *k = fk_put(&g_kv, "a");
    memcpy(k->val, buf, sizeof(buf));
    k->len = sizeof(buf);
    boot(&g_st, &g_kv);
    CHECK(amusant_store_load(&g_st) == AMUSANT_UNSUPPORTED && amusant_store_state(&g_st) == AMUSANT_STORE_INCOMPATIBLE);
    amusant_nec_frame_t f = frame_n(1);
    uint16_t id;
    CHECK(amusant_store_save(&g_st, AMUSANT_SRC_LOCAL_UI, true, &f, 0, &id) == AMUSANT_UNAVAILABLE);
    CHECK(g_kv.sets == 0 && !memcmp(fk_find(&g_kv, "a")->val, buf, sizeof(buf)));
}

static void test_io_error_on_load(void)
{
    fresh_kv(&g_kv);
    g_kv.fail_get = true;
    boot(&g_st, &g_kv);
    CHECK(amusant_store_load(&g_st) == AMUSANT_IO_ERROR);
    /* Unreadable: refused (fail closed), and nothing erased or written for a mere read error. */
    CHECK(amusant_store_state(&g_st) == AMUSANT_STORE_IO_FAILED && g_kv.sets == 0 && g_kv.erases == 0);
    amusant_nec_frame_t got, f = frame_n(1);
    uint16_t id;
    CHECK(amusant_store_resolve(&g_st, "ir1", AMUSANT_SRC_LOCAL_UI, &got) == AMUSANT_UNAVAILABLE);
    CHECK(amusant_store_save(&g_st, AMUSANT_SRC_LOCAL_UI, true, &f, 0, &id) == AMUSANT_UNAVAILABLE);
    g_kv.fail_get = false;
    CHECK(amusant_store_load(&g_st) == AMUSANT_OK && amusant_store_state(&g_st) == AMUSANT_STORE_READY);
}

/* Property: whatever fails during a commit (nothing written, part written, garbage,
 * written but reported failed, NVS full, read-back mismatch, budget), a reboot
 * loads either the image before the operation or the one it would have made,
 * never anything else, and the RAM copy stays the old one. */
static void test_interrupted_commit_property(void)
{
    static fkv_t twin;
    static amusant_store_t twin_st;
    fresh_kv(&g_kv);
    boot(&g_st, &g_kv);
    amusant_store_load(&g_st);
    uint32_t outcome_old = 0, outcome_new = 0;
    for (int i = 0; i < 400; i++) {
        /* Twin: the same NVS without faults, for the expected new image. */
        twin = g_kv;
        twin.fail_set_at = 0;
        twin.corrupt_readback = false;
        amusant_kv_port_t tkv = {f_get, f_set, f_erase, f_commit, f_budget, f_used, &twin};
        static flock_t tr, tio;
        amusant_store_init(&twin_st, tkv, (amusant_lock_port_t){l_lock, l_unlock, &tr},
                           (amusant_lock_port_t){l_lock, l_unlock, &tio});
        amusant_store_load(&twin_st);
        CHECK(image_eq(&twin_st.img, &g_st.img));

        uint32_t op = rnd32() % 4;
        amusant_nec_frame_t f = frame_n(rnd32());
        uint16_t target = g_st.img.count ? g_st.img.rec[rnd32() % g_st.img.count].id : 0;
        if (op == 0 && g_st.img.count >= AMUSANT_STORE_CAPACITY) {
            op = 2; /* full: delete instead */
        }
        if (!target && op != 0) {
            op = 0;
        }
        uint32_t fault = rnd32() % 8; /* 0: none */
        if (fault >= 1 && fault <= 5) {
            g_kv.fail_set_at = 1;
            g_kv.fail_mode = (int)fault;
        } else if (fault == 6) {
            g_kv.corrupt_readback = true;
        } else if (fault == 7) {
            g_kv.avail = 100;
        }
        amusant_store_image_t before = g_st.img;
        uint16_t id;
        amusant_status_t r, rt;
        switch (op) {
        case 0:
            r = amusant_store_save(&g_st, AMUSANT_SRC_LOCAL_UI, true, &f, 0, &id);
            rt = amusant_store_save(&twin_st, AMUSANT_SRC_LOCAL_UI, true, &f, 0, &id);
            break;
        case 1:
            r = amusant_store_save(&g_st, AMUSANT_SRC_LOCAL_UI, true, &f, target, &id);
            rt = amusant_store_save(&twin_st, AMUSANT_SRC_LOCAL_UI, true, &f, target, &id);
            break;
        case 2:
            r = amusant_store_delete(&g_st, AMUSANT_SRC_LOCAL_UI, true, target);
            rt = amusant_store_delete(&twin_st, AMUSANT_SRC_LOCAL_UI, true, target);
            break;
        default: {
            bool allow = true; /* the opposite of the current value, so the operation writes */
            for (unsigned k = 0; k < g_st.img.count; k++) {
                if (g_st.img.rec[k].id == target) {
                    allow = !g_st.img.rec[k].remote_allowed;
                }
            }
            r = amusant_store_set_remote(&g_st, AMUSANT_SRC_LOCAL_UI, true, target, allow);
            rt = amusant_store_set_remote(&twin_st, AMUSANT_SRC_LOCAL_UI, true, target, allow);
            break;
        }
        }
        CHECK(rt == AMUSANT_OK);
        g_kv.fail_set_at = 0;
        g_kv.corrupt_readback = false;
        g_kv.avail = 1386;
        if (r == AMUSANT_OK) {
            CHECK(fault == 0 && image_eq(&g_st.img, &twin_st.img));
        } else {
            CHECK(fault != 0 && image_eq(&g_st.img, &before)); /* RAM keeps the committed image */
        }
        /* Reboot. */
        boot(&g_st2, &g_kv);
        CHECK(amusant_store_load(&g_st2) == AMUSANT_OK);
        bool is_old = image_eq(&g_st2.img, &before), is_new = image_eq(&g_st2.img, &twin_st.img);
        CHECK(is_old || is_new);
        if (r == AMUSANT_OK) {
            CHECK(is_new);
        }
        outcome_old += is_old && !is_new;
        outcome_new += is_new && !is_old;
        /* Continue from what the reboot found (as the device would). */
        g_st = g_st2;
        g_st.ram.ctx = &g_ram;
        g_st.io.ctx = &g_io;
    }
    CHECK(outcome_old > 20 && outcome_new > 20); /* both outcomes were exercised */
    CHECK(upstream_untouched(&g_kv));
}

static void test_owner_wipe(void)
{
    fresh_kv(&g_kv);
    boot(&g_st, &g_kv);
    amusant_store_load(&g_st);
    uint16_t id;
    for (uint32_t n = 1; n <= 5; n++) {
        amusant_nec_frame_t f = frame_n(n);
        amusant_store_save(&g_st, AMUSANT_SRC_LOCAL_UI, true, &f, 0, &id);
    }
    amusant_store_set_remote(&g_st, AMUSANT_SRC_LOCAL_UI, true, 3, true);
    CHECK(amusant_store_owner_wipe(&g_st));
    CHECK(amusant_store_state(&g_st) == AMUSANT_STORE_WIPED);
    CHECK(!fk_find(&g_kv, "a") && !fk_find(&g_kv, "b") && !fk_find(&g_kv, "w"));
    amusant_nec_frame_t got, f = frame_n(9);
    amusant_store_entry_t list[AMUSANT_STORE_CAPACITY];
    amusant_store_state_t s;
    CHECK(amusant_store_list(&g_st, list, AMUSANT_STORE_CAPACITY, &s) == 0 && s == AMUSANT_STORE_WIPED);
    CHECK(amusant_store_resolve(&g_st, "ir3", AMUSANT_SRC_MUSE, &got) == AMUSANT_DENIED);
    CHECK(amusant_store_resolve(&g_st, "ir1", AMUSANT_SRC_LOCAL_UI, &got) == AMUSANT_DENIED);
    CHECK(amusant_store_save(&g_st, AMUSANT_SRC_LOCAL_UI, true, &f, 0, &id) == AMUSANT_DENIED);
    CHECK(amusant_store_load(&g_st) == AMUSANT_DENIED); /* refused until the restart */
    CHECK(!fk_find(&g_kv, "a") && !fk_find(&g_kv, "b"));
    /* Restart: an empty store, IDs from 1 again, no Muse permission left. */
    boot(&g_st2, &g_kv);
    CHECK(amusant_store_load(&g_st2) == AMUSANT_OK && g_st2.img.count == 0 && g_st2.img.next_id == 1);
    CHECK(upstream_untouched(&g_kv));
    /* The tombstone write may fail (NVS full); the erase still counts. */
    amusant_store_save(&g_st2, AMUSANT_SRC_LOCAL_UI, true, &f, 0, &id);
    g_kv.fail_set_key_w = true;
    CHECK(amusant_store_owner_wipe(&g_st2) && !fk_find(&g_kv, "a"));
    g_kv.fail_set_key_w = false;
    /* A never-written store wipes cleanly without creating anything. */
    fresh_kv(&g_kv);
    boot(&g_st, &g_kv);
    CHECK(amusant_store_owner_wipe(&g_st));
    CHECK(!fk_find(&g_kv, "a") && !fk_find(&g_kv, "w"));
}

static void test_owner_wipe_failure(void)
{
    fresh_kv(&g_kv);
    boot(&g_st, &g_kv);
    amusant_store_load(&g_st);
    uint16_t id;
    amusant_nec_frame_t f = frame_n(1), got;
    amusant_store_save(&g_st, AMUSANT_SRC_LOCAL_UI, true, &f, 0, &id);
    amusant_store_set_remote(&g_st, AMUSANT_SRC_LOCAL_UI, true, id, true);
    g_kv.fail_erase = true;
    CHECK(!amusant_store_owner_wipe(&g_st));
    CHECK(amusant_store_state(&g_st) == AMUSANT_STORE_FAILED_CLOSED);
    CHECK(amusant_store_resolve(&g_st, "ir1", AMUSANT_SRC_MUSE, &got) == AMUSANT_DENIED);
    CHECK(amusant_store_resolve(&g_st, "ir1", AMUSANT_SRC_LOCAL_UI, &got) == AMUSANT_DENIED);
    CHECK(amusant_store_save(&g_st, AMUSANT_SRC_LOCAL_UI, true, &f, 0, &id) == AMUSANT_DENIED);
    CHECK(fk_find(&g_kv, "w") != NULL); /* tombstone: every boot finishes the wipe first */
    /* Reboot with erase still failing: still refused, the old records never shown. */
    boot(&g_st2, &g_kv);
    CHECK(amusant_store_load(&g_st2) == AMUSANT_DENIED && amusant_store_state(&g_st2) == AMUSANT_STORE_FAILED_CLOSED);
    CHECK(amusant_store_resolve(&g_st2, "ir1", AMUSANT_SRC_LOCAL_UI, &got) == AMUSANT_DENIED);
    /* Reboot once NVS works: the wipe completes before any access; nothing of the old owner remains. */
    g_kv.fail_erase = false;
    boot(&g_st2, &g_kv);
    CHECK(amusant_store_load(&g_st2) == AMUSANT_OK && g_st2.img.count == 0);
    CHECK(!fk_find(&g_kv, "a") && !fk_find(&g_kv, "b") && !fk_find(&g_kv, "w"));
    /* The wipe cannot get the io lock (a commit hung): fail closed, too. */
    amusant_store_save(&g_st2, AMUSANT_SRC_LOCAL_UI, true, &f, 0, &id);
    g_io.fail = true;
    CHECK(!amusant_store_owner_wipe(&g_st2) && amusant_store_state(&g_st2) == AMUSANT_STORE_FAILED_CLOSED);
    g_io.fail = false;
    /* Even the ram lock failing still leaves the store closed. */
    boot(&g_st, &g_kv);
    amusant_store_load(&g_st);
    g_ram.fail = true;
    amusant_store_owner_wipe(&g_st);
    g_ram.fail = false;
    CHECK(amusant_store_state(&g_st) == AMUSANT_STORE_WIPED);
    CHECK(upstream_untouched(&g_kv));
}

static void test_jobs(void)
{
    fresh_kv(&g_kv);
    boot(&g_st, &g_kv);
    amusant_store_job_t job = {.id = 77, .kind = AMUSANT_STORE_JOB_LOAD, .source = AMUSANT_SRC_LOCAL_UI};
    amusant_store_job_result_t res;
    amusant_store_run_job(&g_st, &job, &res);
    CHECK(res.id == 77 && res.status == AMUSANT_OK && res.kind == AMUSANT_STORE_JOB_LOAD);
    job = (amusant_store_job_t){.id = 78, .kind = AMUSANT_STORE_JOB_SAVE, .source = AMUSANT_SRC_LOCAL_UI,
                                .confirmed = true, .frame = frame_n(4)};
    amusant_store_run_job(&g_st, &job, &res);
    CHECK(res.id == 78 && res.status == AMUSANT_OK && res.record == 1);
    job = (amusant_store_job_t){.id = 79, .kind = AMUSANT_STORE_JOB_SET_REMOTE, .source = AMUSANT_SRC_LOCAL_UI,
                                .confirmed = true, .record = 1, .remote_allowed = true};
    amusant_store_run_job(&g_st, &job, &res);
    CHECK(res.status == AMUSANT_OK);
    job = (amusant_store_job_t){.id = 80, .kind = AMUSANT_STORE_JOB_DELETE, .source = AMUSANT_SRC_MUSE,
                                .confirmed = true, .record = 1};
    amusant_store_run_job(&g_st, &job, &res);
    CHECK(res.status == AMUSANT_DENIED);
    job.kind = AMUSANT_STORE_JOB_COUNT_;
    amusant_store_run_job(&g_st, &job, &res);
    CHECK(res.status == AMUSANT_INVALID);
}

/* A store written by another or newer firmware holds a record with a variant, a long-frame reference or a kind this
 * firmware does not know: only that record is skipped (hidden, counted), every other record loads and resolves, and a
 * rewrite keeps the hidden record byte for byte. A malformed layout is still damage (test_corrupt_slots). */
static void test_unknown_record_skipped(void)
{
    fresh_kv(&g_kv);
    boot(&g_st, &g_kv);
    CHECK(amusant_store_load(&g_st) == AMUSANT_OK);
    uint16_t id = 0;
    for (uint32_t n = 1; n <= 4; n++) {
        amusant_nec_frame_t f = frame_n(n);
        CHECK(amusant_store_save(&g_st, AMUSANT_SRC_LOCAL_UI, true, &f, 0, &id) == AMUSANT_OK && id == n);
    }
    amusant_store_image_t img = g_st.img;
    img.generation += 1;
    img.rec[1].frame.variant = 9;                                                       /* unknown variant */
    img.rec[2].frame = (amusant_nec_frame_t){.address = 0x0205, .command = 0, .variant = AMUSANT_FRAME_LONG_REF}; /* unknown long protocol 2 */
    img.rec[3].kind = 7;                                                                /* unknown record kind */
    uint8_t bytes[AMUSANT_STORE_IMAGE_BYTES];
    amusant_store_encode(&img, bytes);
    CHECK(f_set(&g_kv, "a", bytes, sizeof(bytes)) == AMUSANT_OK);
    CHECK(f_set(&g_kv, "b", bytes, sizeof(bytes)) == AMUSANT_OK);
    boot(&g_st2, &g_kv);
    CHECK(amusant_store_load(&g_st2) == AMUSANT_OK && amusant_store_state(&g_st2) == AMUSANT_STORE_READY);
    CHECK(g_st2.stats.records_unusable == 3 && amusant_store_unusable_count(&g_st2) == 3 && g_st2.img.count == 4);
    amusant_store_entry_t list[AMUSANT_STORE_CAPACITY];
    CHECK(amusant_store_list(&g_st2, list, AMUSANT_STORE_CAPACITY, NULL) == 1 && list[0].id == 1);
    amusant_nec_frame_t got, want = frame_n(1);
    CHECK(amusant_store_resolve(&g_st2, "ir1", AMUSANT_SRC_LOCAL_UI, &got) == AMUSANT_OK && frame_eq(&got, &want));
    CHECK(amusant_store_resolve(&g_st2, "ir2", AMUSANT_SRC_LOCAL_UI, &got) == AMUSANT_NOT_FOUND);
    CHECK(amusant_store_resolve(&g_st2, "ir3", AMUSANT_SRC_LOCAL_UI, &got) == AMUSANT_NOT_FOUND);
    CHECK(amusant_store_resolve(&g_st2, "ir4", AMUSANT_SRC_LOCAL_UI, &got) == AMUSANT_NOT_FOUND);
    /* Hidden records are not changed through the API; the usable ones still are. */
    CHECK(amusant_store_delete(&g_st2, AMUSANT_SRC_LOCAL_UI, true, 2) == AMUSANT_NOT_FOUND);
    CHECK(amusant_store_set_remote(&g_st2, AMUSANT_SRC_LOCAL_UI, true, 3, true) == AMUSANT_NOT_FOUND);
    CHECK(amusant_store_set_remote(&g_st2, AMUSANT_SRC_LOCAL_UI, true, 1, true) == AMUSANT_OK);
    amusant_nec_frame_t nf = frame_n(6);
    CHECK(amusant_store_save(&g_st2, AMUSANT_SRC_LOCAL_UI, true, &nf, 0, &id) == AMUSANT_OK && id == 5);
    /* After those rewrites a fresh boot still skips exactly the same three and keeps them byte for byte. */
    boot(&g_st, &g_kv);
    CHECK(amusant_store_load(&g_st) == AMUSANT_OK && amusant_store_unusable_count(&g_st) == 3);
    CHECK(g_st.img.rec[1].frame.variant == 9 && g_st.img.rec[2].frame.address == 0x0205 && g_st.img.rec[3].kind == 7);
    CHECK(amusant_store_list(&g_st, list, AMUSANT_STORE_CAPACITY, NULL) == 2);
    CHECK(amusant_store_resolve(&g_st, "ir5", AMUSANT_SRC_LOCAL_UI, &got) == AMUSANT_OK && frame_eq(&got, &nf));
    CHECK(g_ram.depth == 0 && g_io.depth == 0);
}

int main(void)
{
    test_unknown_record_skipped();
    test_bounds();
    test_ids_and_labels();
    test_codec_property();
    test_save_reload_and_slots();
    test_full_overwrite_delete();
    test_policy();
    test_budget_refusal();
    test_corrupt_slots();
    test_newer_schema_untouched();
    test_io_error_on_load();
    test_interrupted_commit_property();
    test_owner_wipe();
    test_owner_wipe_failure();
    test_jobs();
    printf("amusant_store_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}

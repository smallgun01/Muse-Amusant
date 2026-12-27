/*
 * Host tests for task 24 phase 2 (CONFIG_AMUSANT_IR_LEARN_LONG + EXT_RX + PRESETS):
 * - Store schema 1 (596 B) -> schema 2 (868 B) backwards-compatible load & upgrade
 * - Max 4 learned long-frame slots, replace/delete slot reclamation, local-confirmed writes
 * - Unknown record kind skipped per record and preserved byte-for-byte on rewrite
 * - Owner wipe clears learned long frames
 * - Per-record Muse permission (default off) on learned long frames
 * - External G10 learn path decodes AC344 with ZERO EXT_5V rail claim and scrubs rx_summary
 * - Bad AC344 checksum fails cleanly with nothing saved
 * - amusant_ir_send dispatches AMUSANT_FRAME_LONG_LEARNED via shared tx_send_long_bytes and
 *   refuses missing slot / repeats != 0 before any lease or rail claim
 */
#include "amusant_ir.h"
#include "amusant_ir_learn_long.h"
#include "amusant_ir_long.h"
#include "amusant_store.h"

#include <stdio.h>
#include <string.h>

static int g_checks;
static int g_fails;

#define CHECK(cond, msg)                                                     \
    do {                                                                     \
        g_checks++;                                                          \
        if (!(cond)) {                                                       \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, (msg)); \
            g_fails++;                                                       \
        }                                                                    \
    } while (0)

/* ---- fake KV store ---- */
typedef struct {
    bool has_a, has_b, has_w;
    uint8_t a[1024], b[1024], w[16];
    size_t la, lb, lw;
    int sets, commits, erases;
} fake_kv_t;

static amusant_status_t kv_get(void *ctx, const char *key, void *buf, size_t *len)
{
    fake_kv_t *k = ctx;
    bool has = false;
    const uint8_t *src = NULL;
    size_t sl = 0;
    if (strcmp(key, "a") == 0) { has = k->has_a; src = k->a; sl = k->la; }
    else if (strcmp(key, "b") == 0) { has = k->has_b; src = k->b; sl = k->lb; }
    else if (strcmp(key, "w") == 0) { has = k->has_w; src = k->w; sl = k->lw; }
    if (!has) return AMUSANT_NOT_FOUND;
    if (*len < sl) return AMUSANT_INVALID;
    memcpy(buf, src, sl);
    *len = sl;
    return AMUSANT_OK;
}
static amusant_status_t kv_set(void *ctx, const char *key, const void *buf, size_t len)
{
    fake_kv_t *k = ctx;
    k->sets++;
    if (strcmp(key, "a") == 0 && len <= sizeof(k->a)) { memcpy(k->a, buf, len); k->la = len; k->has_a = true; return AMUSANT_OK; }
    if (strcmp(key, "b") == 0 && len <= sizeof(k->b)) { memcpy(k->b, buf, len); k->lb = len; k->has_b = true; return AMUSANT_OK; }
    if (strcmp(key, "w") == 0 && len <= sizeof(k->w)) { memcpy(k->w, buf, len); k->lw = len; k->has_w = true; return AMUSANT_OK; }
    return AMUSANT_RESOURCE_LOW;
}
static amusant_status_t kv_erase(void *ctx, const char *key)
{
    fake_kv_t *k = ctx;
    k->erases++;
    if (strcmp(key, "a") == 0) { k->has_a = false; k->la = 0; return AMUSANT_OK; }
    if (strcmp(key, "b") == 0) { k->has_b = false; k->lb = 0; return AMUSANT_OK; }
    if (strcmp(key, "w") == 0) { k->has_w = false; k->lw = 0; return AMUSANT_OK; }
    return AMUSANT_NOT_FOUND;
}
static amusant_status_t kv_commit(void *ctx) { ((fake_kv_t *)ctx)->commits++; return AMUSANT_OK; }
static amusant_status_t kv_budget(void *ctx, size_t entries) { (void)ctx; (void)entries; return AMUSANT_OK; }
static amusant_status_t kv_used(void *ctx, size_t *entries)
{
    fake_kv_t *k = ctx;
    *entries = (k->has_a ? 1u : 0u) + (k->has_b ? 1u : 0u) + (k->has_w ? 1u : 0u);
    return AMUSANT_OK;
}
static bool fake_lock(void *ctx) { (void)ctx; return true; }
static void fake_unlock(void *ctx) { (void)ctx; }

/* Builds a raw schema-1 (596 B) image with one valid NEC record (ir1, remote_allowed=true). */
static void build_schema1_image(uint8_t out[AMUSANT_STORE_SCHEMA1_BYTES])
{
    memset(out, 0, AMUSANT_STORE_SCHEMA1_BYTES);
    out[0] = 'A'; out[1] = 'I'; out[2] = 'R'; out[3] = '1';
    out[4] = 1u; /* schema 1 */
    out[5] = AMUSANT_STORE_RECORD_BYTES;
    out[6] = AMUSANT_STORE_CAPACITY;
    out[7] = 1u; /* count = 1 */
    out[8] = 1u; /* generation = 1 */
    out[12] = 2u; /* next_id = 2 */
    uint8_t *p = out + AMUSANT_STORE_HEADER_BYTES;
    p[0] = 1u; p[1] = 0u; /* id = 1 */
    p[2] = 0x01u; /* remote_allowed = true */
    p[3] = 1u;    /* PROTO_NEC */
    p[4] = 0x04u; p[5] = 0x00u; /* address = 0x04 */
    p[6] = 0x08u; /* command = 0x08 */
    p[7] = AMUSANT_NEC_STANDARD;
    memcpy(p + 8, "TV1", 3);
    const size_t body = AMUSANT_STORE_SCHEMA1_BYTES - 4u;
    uint32_t crc = amusant_store_crc32(out, body);
    out[body] = (uint8_t)crc; out[body + 1] = (uint8_t)(crc >> 8);
    out[body + 2] = (uint8_t)(crc >> 16); out[body + 3] = (uint8_t)(crc >> 24);
}

/* ---- fake IR port for G10 learn + learned long TX ---- */
typedef struct {
    int rail_claims, rail_releases, audio_begins, audio_ends;
    int rx_ext_opens, rx_closes, tx_opens, tx_closes, tx_long_calls;
    uint32_t now_ms;
    bool rx_ready;
    const uint32_t *rx_words;
    size_t rx_n;
    bool summary_saw_long;
    amusant_store_t *store;
    uint8_t last_tx_proto;
    size_t last_tx_len;
    uint8_t last_tx_bytes[AMUSANT_LONG_LEARN_MAX_PAYLOAD];
} fake_ir_t;

static amusant_status_t p_rail_claim(void *c) { ((fake_ir_t *)c)->rail_claims++; return AMUSANT_OK; }
static amusant_status_t p_rail_rel(void *c) { ((fake_ir_t *)c)->rail_releases++; return AMUSANT_OK; }
static amusant_status_t p_aud_beg(void *c, uint32_t *e) { ((fake_ir_t *)c)->audio_begins++; *e = 1; return AMUSANT_OK; }
static void p_aud_end(void *c) { ((fake_ir_t *)c)->audio_ends++; }
static bool p_aud_pre(void *c, uint32_t e) { (void)c; (void)e; return false; }
static amusant_status_t p_rx_open(void *c) { (void)c; return AMUSANT_OK; }
static amusant_status_t p_rx_open_ext(void *c) { ((fake_ir_t *)c)->rx_ext_opens++; return AMUSANT_OK; }
static amusant_status_t p_rx_arm(void *c) { (void)c; return AMUSANT_OK; }
static amusant_status_t p_rx_take(void *c, const uint32_t **w, size_t *n)
{
    fake_ir_t *f = c;
    if (!f->rx_ready) return AMUSANT_PENDING;
    *w = f->rx_words; *n = f->rx_n; f->rx_ready = false;
    return AMUSANT_OK;
}
static void p_rx_close(void *c) { ((fake_ir_t *)c)->rx_closes++; }
static amusant_status_t p_tx_open(void *c) { ((fake_ir_t *)c)->tx_opens++; return AMUSANT_OK; }
static amusant_status_t p_tx_send(void *c, const uint32_t *w, size_t n, uint32_t ms) { (void)c; (void)w; (void)n; (void)ms; return AMUSANT_OK; }
static void p_tx_close(void *c) { ((fake_ir_t *)c)->tx_closes++; }
static uint32_t p_now(void *c) { return ((fake_ir_t *)c)->now_ms; }
static void p_summary(void *c, const struct amusant_ir_learn_result *res)
{
    fake_ir_t *f = c;
    if (res->have_long || res->long_frame.len != 0) f->summary_saw_long = true;
}
static amusant_status_t p_tx_long_bytes(void *c, uint8_t proto, const uint8_t *bytes, size_t len, uint32_t ms)
{
    (void)ms;
    fake_ir_t *f = c;
    f->tx_long_calls++;
    f->last_tx_proto = proto;
    f->last_tx_len = len;
    if (len <= sizeof(f->last_tx_bytes)) memcpy(f->last_tx_bytes, bytes, len);
    return AMUSANT_OK;
}
static bool p_slot_load(void *c, uint8_t proto, uint8_t slot_id, amusant_learnlong_frame_t *out)
{
    return amusant_store_load_long_slot(((fake_ir_t *)c)->store, proto, slot_id, out);
}

static uint32_t rx_word(uint32_t m, uint32_t s) { return amusant_rmt_word(m, false, s, true); }
static size_t build_ac344_rx(const uint8_t bytes[43], uint32_t *out)
{
    size_t n = 0;
    out[n++] = rx_word(3460, 1642);
    for (size_t i = 0; i < 43u; i++) {
        for (unsigned bit = 0; bit < 8u; bit++) {
            out[n++] = rx_word(490, ((bytes[i] >> bit) & 1u) ? 1200 : 420);
        }
    }
    out[n++] = amusant_rmt_word(487, false, 0u, true);
    return n;
}

int main(void)
{
    const amusant_long_frame_t *on_ref = amusant_long_find((uint16_t)(AMUSANT_LONG_PROTO_HITACHI_AC344 << 8 | 1u));
    const amusant_long_frame_t *off_ref = amusant_long_find((uint16_t)(AMUSANT_LONG_PROTO_HITACHI_AC344 << 8 | 2u));
    CHECK(on_ref && off_ref, "built-in AC344 refs present");

    /* 1. Schema 1 (596 B) loads cleanly into schema 2 (868 B) store. */
    fake_kv_t kv;
    memset(&kv, 0, sizeof(kv));
    build_schema1_image(kv.a);
    kv.la = AMUSANT_STORE_SCHEMA1_BYTES;
    kv.has_a = true;

    amusant_kv_port_t kvp = {kv_get, kv_set, kv_erase, kv_commit, kv_budget, kv_used, &kv};
    amusant_lock_port_t lkp = {fake_lock, fake_unlock, NULL};
    amusant_store_t st;
    amusant_store_init(&st, kvp, lkp, lkp);
    CHECK(amusant_store_load(&st) == AMUSANT_OK, "schema 1 loads cleanly");

    amusant_nec_frame_t f;
    CHECK(amusant_store_resolve(&st, "ir1", AMUSANT_SRC_MUSE, &f) == AMUSANT_OK && f.command == 0x08u, "legacy ir1 preserved");

    /* 2. Prepare learned long frames. */
    amusant_learnlong_frame_t lf_on, lf_off;
    memset(&lf_on, 0, sizeof(lf_on));
    lf_on.proto = AMUSANT_LONG_PROTO_HITACHI_AC344;
    lf_on.len = 43u;
    memcpy(lf_on.bytes, on_ref->bytes, 43u);
    lf_on.bytes[13] = 0x64u; lf_on.bytes[14] = 0x9Bu; /* 25 C */
    lf_off = lf_on;
    lf_off.bytes[27] = 0xE1u; lf_off.bytes[28] = 0x1Eu; /* OFF */

    /* Non-local / unconfirmed save refused. */
    uint16_t id2 = 0;
    CHECK(amusant_store_save_long(&st, AMUSANT_SRC_MUSE, true, &lf_on, "AC ON", 0, &id2) == AMUSANT_DENIED, "Muse save denied");
    CHECK(amusant_store_save_long(&st, AMUSANT_SRC_LOCAL_UI, false, &lf_on, "AC ON", 0, &id2) == AMUSANT_DENIED, "unconfirmed save denied");

    /* Save upgrades slot b to schema 2 (868 B). */
    CHECK(amusant_store_save_long(&st, AMUSANT_SRC_LOCAL_UI, true, &lf_on, "AC ON", 0, &id2) == AMUSANT_OK && id2 == 2u, "save long ir2");
    CHECK(kv.has_b && kv.lb == AMUSANT_STORE_IMAGE_BYTES && kv.lb == 868u, "upgraded to schema 2 (868 B)");

    /* Reload into fresh store: both legacy ir1 and learned ir2 survive! */
    amusant_store_t st2;
    amusant_store_init(&st2, kvp, lkp, lkp);
    CHECK(amusant_store_load(&st2) == AMUSANT_OK, "reload schema 2 ok");
    CHECK(amusant_store_resolve(&st2, "ir1", AMUSANT_SRC_MUSE, &f) == AMUSANT_OK, "ir1 survived upgrade");
    CHECK(amusant_store_resolve(&st2, "ir2", AMUSANT_SRC_MUSE, &f) == AMUSANT_DENIED, "ir2 Muse default off");
    CHECK(amusant_store_resolve(&st2, "ir2", AMUSANT_SRC_LOCAL_UI, &f) == AMUSANT_OK && amusant_frame_is_long_learned(&f), "ir2 local UI ok");

    amusant_learnlong_frame_t rb;
    CHECK(amusant_store_read_long(&st2, "ir2", AMUSANT_SRC_BENCH, &rb) == AMUSANT_OK && memcmp(rb.bytes, lf_on.bytes, 43u) == 0, "ir2 readback exact");
    CHECK(amusant_store_read_long(&st2, "ir2", AMUSANT_SRC_MUSE, &rb) == AMUSANT_DENIED, "Muse read_long denied when off");
    CHECK(amusant_store_set_remote(&st2, AMUSANT_SRC_LOCAL_UI, true, 2u, true) == AMUSANT_OK, "allow Muse on ir2");
    CHECK(amusant_store_resolve(&st2, "ir2", AMUSANT_SRC_MUSE, &f) == AMUSANT_OK, "ir2 Muse allowed after opt-in");

    /* 3. 4-slot cap: add 3 more (total 4), 5th refused! */
    uint16_t id3 = 0, id4 = 0, id5 = 0, id6 = 0;
    CHECK(amusant_store_save_long(&st2, AMUSANT_SRC_LOCAL_UI, true, &lf_off, "AC OFF", 0, &id3) == AMUSANT_OK, "slot 2");
    CHECK(amusant_store_save_long(&st2, AMUSANT_SRC_LOCAL_UI, true, &lf_on, "AC 2", 0, &id4) == AMUSANT_OK, "slot 3");
    CHECK(amusant_store_save_long(&st2, AMUSANT_SRC_LOCAL_UI, true, &lf_off, "AC 3", 0, &id5) == AMUSANT_OK, "slot 4");
    CHECK(amusant_store_save_long(&st2, AMUSANT_SRC_LOCAL_UI, true, &lf_on, "AC 4", 0, &id6) == AMUSANT_RESOURCE_LOW, "5th slot refused");

    /* Replace reuses slot & clears remote_allowed; delete frees slot! */
    CHECK(amusant_store_save_long(&st2, AMUSANT_SRC_LOCAL_UI, true, &lf_off, "AC ON2", id2, &id2) == AMUSANT_OK, "replace reuses slot");
    CHECK(amusant_store_resolve(&st2, "ir2", AMUSANT_SRC_MUSE, &f) == AMUSANT_DENIED, "replace clears remote_allowed");
    CHECK(amusant_store_delete(&st2, AMUSANT_SRC_LOCAL_UI, true, id5) == AMUSANT_OK, "delete frees slot");
    CHECK(amusant_store_save_long(&st2, AMUSANT_SRC_LOCAL_UI, true, &lf_on, "AC 5", 0, &id6) == AMUSANT_OK, "reclaimed slot usable");

    /* 4. Unknown record kind skipped per record & preserved byte-for-byte on rewrite. */
    uint8_t img_raw[AMUSANT_STORE_IMAGE_BYTES];
    amusant_store_image_t unk_img;
    memset(&unk_img, 0, sizeof(unk_img));
    unk_img.generation = 1;
    unk_img.next_id = 3;
    unk_img.count = 2;
    unk_img.rec[0].id = 1;
    unk_img.rec[0].kind = 7u; /* unknown kind */
    unk_img.rec[0].frame = (amusant_nec_frame_t){0x1234u, 0x56u, 9u};
    strcpy(unk_img.rec[0].label, "FUT");
    unk_img.rec[1].id = 2;
    unk_img.rec[1].frame = (amusant_nec_frame_t){0x04u, 0x08u, AMUSANT_NEC_STANDARD};
    strcpy(unk_img.rec[1].label, "NEC");
    amusant_store_encode(&unk_img, img_raw);
    memset(&kv, 0, sizeof(kv));
    memcpy(kv.a, img_raw, sizeof(img_raw)); kv.la = sizeof(img_raw); kv.has_a = true;
    amusant_store_init(&st, kvp, lkp, lkp);
    CHECK(amusant_store_load(&st) == AMUSANT_OK, "unknown kind loads");
    CHECK(amusant_store_unusable_count(&st) == 1u, "unknown kind hidden");
    CHECK(amusant_store_resolve(&st, "ir1", AMUSANT_SRC_LOCAL_UI, &f) == AMUSANT_NOT_FOUND, "unknown kind not resolvable");
    CHECK(amusant_store_save_long(&st, AMUSANT_SRC_LOCAL_UI, true, &lf_on, "AC", 0, &id3) == AMUSANT_OK, "rewrite with unknown kind");
    CHECK(kv.has_b && kv.b[AMUSANT_STORE_HEADER_BYTES + 3] == 7u && kv.b[AMUSANT_STORE_HEADER_BYTES + 7] == 9u, "unknown kind preserved byte-for-byte");

    /* 5. External G10 learn decodes AC344 with ZERO EXT_5V rail claim & scrubs rx_summary. */
    fake_ir_t fi;
    memset(&fi, 0, sizeof(fi));
    fi.store = &st2;
    amusant_lease_mgr_t leases;
    amusant_lease_init(&leases, lkp);
    amusant_ir_port_t port = {
        .rail_claim = p_rail_claim, .rail_release = p_rail_rel,
        .audio_excl_begin = p_aud_beg, .audio_excl_end = p_aud_end, .audio_preempted = p_aud_pre,
        .rx_open = p_rx_open, .rx_open_ext = p_rx_open_ext, .rx_arm = p_rx_arm, .rx_take = p_rx_take, .rx_close = p_rx_close,
        .tx_open = p_tx_open, .tx_send = p_tx_send, .tx_close = p_tx_close,
        .tx_send_long_bytes = p_tx_long_bytes, .long_slot_load = p_slot_load,
        .now_ms = p_now, .rx_summary = p_summary, .ctx = &fi,
    };
    amusant_ir_t ir;
    amusant_ir_init(&ir, &port, &leases, (amusant_ir_policy_t){.enabled = true, .rail_allowed = true, .rx_mark_level = false});

    uint32_t words[400];
    size_t nw = build_ac344_rx(lf_on.bytes, words);
    fi.rx_words = words; fi.rx_n = nw; fi.rx_ready = true;
    CHECK(amusant_ir_ext_learn_begin(&ir, 5000u) == AMUSANT_PENDING, "ext learn start");
    amusant_ir_learn_result_t lres;
    CHECK(amusant_ir_learn_poll(&ir, &lres) == AMUSANT_OK, "ext learn AC344 ok");
    CHECK(lres.have_long && memcmp(lres.long_frame.bytes, lf_on.bytes, 43u) == 0, "learned bytes exact");
    CHECK(fi.rail_claims == 0 && fi.rail_releases == 0, "ZERO EXT_5V claim for external RX learn");
    CHECK(!fi.summary_saw_long, "rx_summary never sees learned long bytes");

    /* Bad checksum rejected cleanly. */
    uint8_t bad[43];
    memcpy(bad, lf_on.bytes, 43u);
    bad[10] ^= 0x01u;
    nw = build_ac344_rx(bad, words);
    fi.rx_words = words; fi.rx_n = nw; fi.rx_ready = true;
    CHECK(amusant_ir_ext_learn_begin(&ir, 5000u) == AMUSANT_PENDING, "ext learn bad start");
    CHECK(amusant_ir_learn_poll(&ir, &lres) == AMUSANT_INVALID && !lres.have_long, "bad checksum rejected");

    /* 6. amusant_ir_send sends learned long frame via shared tx_send_long_bytes; refuses invalid slot / repeats != 0. */
    amusant_nec_frame_t lf_tok;
    CHECK(amusant_store_resolve(&st2, "ir2", AMUSANT_SRC_LOCAL_UI, &lf_tok) == AMUSANT_OK, "resolve ir2 token");
    CHECK(amusant_ir_send(&ir, &lf_tok, 1u) == AMUSANT_INVALID && fi.rail_claims == 0, "repeats != 0 refused before rail");
    amusant_nec_frame_t bad_tok = amusant_frame_make_long_learned(AMUSANT_LONG_PROTO_HITACHI_AC344, 4u, 43u);
    CHECK(amusant_store_delete(&st2, AMUSANT_SRC_LOCAL_UI, true, id6) == AMUSANT_OK, "clear slot 4");
    CHECK(amusant_ir_send(&ir, &bad_tok, 0u) == AMUSANT_UNSUPPORTED && fi.rail_claims == 0, "missing slot refused before rail");

    CHECK(amusant_ir_send(&ir, &lf_tok, 0u) == AMUSANT_SENT, "learned long send ok");
    CHECK(fi.tx_long_calls == 1 && fi.last_tx_proto == AMUSANT_LONG_PROTO_HITACHI_AC344 && fi.last_tx_len == 43u, "shared tx path used");
    CHECK(memcmp(fi.last_tx_bytes, lf_off.bytes, 43u) == 0, "sent exact replaced payload");
    CHECK(fi.rail_claims == 1 && fi.rail_releases == 1, "EXT_5V claimed and released");

    /* 7. Owner wipe clears learned long frames! */
    CHECK(amusant_store_owner_wipe(&st2), "owner wipe ok");
    CHECK(amusant_store_read_long(&st2, "ir2", AMUSANT_SRC_LOCAL_UI, &rb) == AMUSANT_DENIED, "wiped store denies read");

    printf("amusant_store_learn_long_test: %d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}

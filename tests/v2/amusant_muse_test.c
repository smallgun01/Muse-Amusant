/*
 * Host tests for the G1 task 6 Muse commands: the command core
 * (amusant_muse.c), its cJSON adapter (amusant_muse_json.c) and the broker
 * opt-in/session paths (amusant_broker.c). Build and run:
 *   python tests/v2/run_host_c_tests.py
 *
 * The code under test is the real code, wired to the real broker, IR service,
 * lease manager and signal store. Only the hardware port (counts every call;
 * its transmit counter is the physical-effect check), the clock, the locks and
 * the NVS key-value port are fakes. The cJSON used is the SDK's own copy.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "amusant_broker.h"
#include "amusant_ir.h"
#include "amusant_lease.h"
#include "amusant_muse.h"
#include "amusant_muse_json.h"
#include "amusant_muse_json_internal.h"
#include "amusant_store.h"
#include "cJSON.h"

static int g_failures, g_checks;
#define CHECK(cond)                                                                  \
    do {                                                                             \
        g_checks++;                                                                  \
        if (!(cond)) {                                                               \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            g_failures++;                                                            \
        }                                                                            \
    } while (0)

/* ======================================================================= fakes */

typedef struct {
    int locks, unlocks;
    bool fail;
} flock_t;

static bool fl_lock(void *c)
{
    flock_t *l = c;
    if (l->fail) {
        return false;
    }
    l->locks++;
    return true;
}
static void fl_unlock(void *c)
{
    ((flock_t *)c)->unlocks++;
}

/* Hardware port: everything succeeds; tx_sends is the physical transmission counter. */
typedef struct {
    uint32_t now;
    int physical, tx_sends, tx_open, tx_close, rail_claim, rail_release;
    bool rail_on, tx_is_open;
} hw_t;

static amusant_status_t h_rail_claim(void *c)
{
    hw_t *h = c;
    h->physical++;
    h->rail_claim++;
    h->rail_on = true;
    return AMUSANT_OK;
}
static amusant_status_t h_rail_release(void *c)
{
    hw_t *h = c;
    h->physical++;
    h->rail_release++;
    h->rail_on = false;
    return AMUSANT_OK;
}
static amusant_status_t h_audio_begin(void *c, uint32_t *e)
{
    (void)c;
    *e = 0;
    return AMUSANT_OK;
}
static void h_audio_end(void *c)
{
    (void)c;
}
static bool h_preempted(void *c, uint32_t e)
{
    (void)c;
    (void)e;
    return false;
}
static amusant_status_t h_rx_open(void *c)
{
    (void)c;
    return AMUSANT_IO_ERROR;
}
static amusant_status_t h_rx_arm(void *c)
{
    (void)c;
    return AMUSANT_IO_ERROR;
}
static amusant_status_t h_rx_take(void *c, const uint32_t **w, size_t *n)
{
    (void)c;
    (void)w;
    (void)n;
    return AMUSANT_PENDING;
}
static void h_rx_close(void *c)
{
    (void)c;
}
static amusant_status_t h_tx_open(void *c)
{
    hw_t *h = c;
    h->physical++;
    h->tx_open++;
    h->tx_is_open = true;
    return AMUSANT_OK;
}
static amusant_status_t h_tx_send(void *c, const uint32_t *w, size_t n, uint32_t t)
{
    hw_t *h = c;
    (void)w;
    (void)n;
    (void)t;
    h->physical++;
    h->tx_sends++;
    return AMUSANT_OK;
}
static void h_tx_close(void *c)
{
    hw_t *h = c;
    h->physical++;
    h->tx_close++;
    h->tx_is_open = false;
}
static uint32_t h_now(void *c)
{
    return ((hw_t *)c)->now;
}

/* NVS key-value port: three keys in RAM. */
typedef struct {
    bool used;
    char key[4];
    uint8_t val[700];
    size_t len;
} fkey_t;
typedef struct {
    fkey_t k[3];
    bool fail_get;
} fkv_t;

static fkey_t *fk_find(fkv_t *f, const char *key)
{
    for (int i = 0; i < 3; i++) {
        if (f->k[i].used && !strcmp(f->k[i].key, key)) {
            return &f->k[i];
        }
    }
    return NULL;
}
static amusant_status_t f_get(void *c, const char *key, void *buf, size_t *len)
{
    fkv_t *f = c;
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
static amusant_status_t f_set(void *c, const char *key, const void *buf, size_t len)
{
    fkv_t *f = c;
    fkey_t *e = fk_find(f, key);
    for (int i = 0; !e && i < 3; i++) {
        if (!f->k[i].used) {
            e = &f->k[i];
            memset(e, 0, sizeof(*e));
            e->used = true;
            snprintf(e->key, sizeof(e->key), "%s", key);
        }
    }
    if (!e || len > sizeof(e->val)) {
        return AMUSANT_RESOURCE_LOW;
    }
    e->len = len;
    memcpy(e->val, buf, len);
    return AMUSANT_OK;
}
static amusant_status_t f_erase(void *c, const char *key)
{
    fkey_t *e = fk_find(c, key);
    if (!e) {
        return AMUSANT_NOT_FOUND;
    }
    e->used = false;
    return AMUSANT_OK;
}
static amusant_status_t f_commit(void *c)
{
    (void)c;
    return AMUSANT_OK;
}
static amusant_status_t f_budget(void *c, size_t n)
{
    (void)c;
    (void)n;
    return AMUSANT_OK;
}
static amusant_status_t f_used(void *c, size_t *n)
{
    (void)c;
    *n = 0;
    return AMUSANT_OK;
}

/* ======================================================================= rig */

typedef struct {
    char rid[AMUSANT_MUSE_REQID_MAX + 1];
    uint64_t gen;
    char text[AMUSANT_MUSE_RESULT_MAX + 1];
} result_t;

typedef struct {
    hw_t hw;
    flock_t lease_lock, broker_lock, muse_lock, ram_lock, io_lock;
    amusant_lease_mgr_t leases;
    amusant_ir_t ir;
    amusant_broker_t broker;
    fkv_t kv;
    amusant_store_t store;
    amusant_muse_t muse;
    /* fake store task */
    bool load_pending;
    amusant_status_t load_status; /* what port.load returns */
    int loads;
    /* captured async results */
    result_t res[32];
    int nres;
} rig_t;

static rig_t *g_rig;

static amusant_status_t p_submit(void *c, const amusant_request_t *req)
{
    rig_t *r = c;
    return amusant_broker_submit(&r->broker, req);
}
static size_t p_list(void *c, amusant_store_entry_t *out, size_t cap, amusant_store_state_t *st)
{
    rig_t *r = c;
    return amusant_store_list(&r->store, out, cap, st);
}
static amusant_status_t p_load(void *c, uint32_t id)
{
    rig_t *r = c;
    (void)id;
    r->loads++;
    if (r->load_status == AMUSANT_PENDING) {
        r->load_pending = true;
    }
    return r->load_status;
}
static uint32_t p_now(void *c)
{
    return ((rig_t *)c)->hw.now;
}
static void p_session(void *c, uint32_t g)
{
    rig_t *r = c;
    amusant_broker_session_changed(&r->broker, g);
}
static void p_remote(void *c, bool e)
{
    rig_t *r = c;
    amusant_broker_set_remote(&r->broker, e);
}

/* upstream's noise_ctrl_send_command_result stand-in */
static void capture(uint64_t gen, const char *rid, cJSON *result)
{
    rig_t *r = g_rig;
    if (r->nres < 32) {
        result_t *x = &r->res[r->nres++];
        snprintf(x->rid, sizeof(x->rid), "%s", rid);
        x->gen = gen;
        char *t = cJSON_PrintUnformatted(result);
        snprintf(x->text, sizeof(x->text), "%s", t ? t : "");
        free(t);
    }
    cJSON_Delete(result);
}

static amusant_nec_frame_t frame_n(unsigned n)
{
    amusant_nec_frame_t f = {.address = (uint16_t)(0x10 + n), .command = (uint8_t)(0x20 + n), .variant = AMUSANT_NEC_STANDARD};
    return f;
}

/* Boot the store (loads it), save `n` records, allow those in `allow_mask`, then "reboot". */
static void rig_init(rig_t *r, bool rail_allowed, unsigned n, unsigned allow_mask, const char *const *labels)
{
    memset(r, 0, sizeof(*r));
    g_rig = r;
    r->hw.now = 0xFFFFF000u; /* near the 32-bit wrap */
    const amusant_ir_port_t port = {h_rail_claim, h_rail_release, h_audio_begin, h_audio_end, h_preempted, h_rx_open, h_rx_arm,
                                    h_rx_take,    h_rx_close,     h_tx_open,      h_tx_send,   h_tx_close,  h_now,    &r->hw,    NULL, NULL, NULL, NULL};
    amusant_lease_init(&r->leases, (amusant_lock_port_t){fl_lock, fl_unlock, &r->lease_lock});
    amusant_ir_init(&r->ir, &port, &r->leases, (amusant_ir_policy_t){true, rail_allowed, false});
    amusant_kv_port_t kv = {f_get, f_set, f_erase, f_commit, f_budget, f_used, &r->kv};
    amusant_store_init(&r->store, kv, (amusant_lock_port_t){fl_lock, fl_unlock, &r->ram_lock},
                       (amusant_lock_port_t){fl_lock, fl_unlock, &r->io_lock});
    CHECK(amusant_store_load(&r->store) == AMUSANT_OK);
    for (unsigned i = 0; i < n; i++) {
        amusant_nec_frame_t f = frame_n(i);
        uint16_t id = 0;
        CHECK(amusant_store_save(&r->store, AMUSANT_SRC_LOCAL_UI, true, &f, 0, &id) == AMUSANT_OK);
        (void)labels; /* labels are written below through the image when requested */
        if (allow_mask & (1u << i)) {
            CHECK(amusant_store_set_remote(&r->store, AMUSANT_SRC_LOCAL_UI, true, id, true) == AMUSANT_OK);
        }
    }
    if (labels) {
        /* labels have no setter in the store API: patch the image and re-encode, as a load would see it */
        amusant_store_image_t img = r->store.img;
        for (unsigned i = 0; i < n && labels[i]; i++) {
            snprintf(img.rec[i].label, sizeof(img.rec[i].label), "%s", labels[i]);
        }
        img.generation += 1;
        uint8_t buf[AMUSANT_STORE_IMAGE_BYTES];
        amusant_store_encode(&img, buf);
        f_set(&r->kv, r->store.slot == 0 ? AMUSANT_STORE_KEY_B : AMUSANT_STORE_KEY_A, buf, sizeof(buf));
    }
    /* reboot: a fresh, unloaded store over the same NVS; the broker resolves through it */
    memset(&r->store, 0, sizeof(r->store));
    memset(&r->ram_lock, 0, sizeof(r->ram_lock));
    memset(&r->io_lock, 0, sizeof(r->io_lock));
    amusant_store_init(&r->store, kv, (amusant_lock_port_t){fl_lock, fl_unlock, &r->ram_lock},
                       (amusant_lock_port_t){fl_lock, fl_unlock, &r->io_lock});
    amusant_broker_init(&r->broker, (amusant_lock_port_t){fl_lock, fl_unlock, &r->broker_lock}, &r->ir,
                        (amusant_record_port_t){amusant_store_resolve, &r->store}, (amusant_broker_policy_t){false});
    amusant_muse_port_t mp = {.submit = p_submit,
                              .list = p_list,
                              .load = p_load,
                              .now_ms = p_now,
                              .send = amusant_muse_json_port_send,
                              .session = p_session,
                              .set_remote = p_remote,
                              .lock = {fl_lock, fl_unlock, &r->muse_lock},
                              .ctx = r};
    amusant_muse_init(&r->muse, mp);
    r->load_status = AMUSANT_PENDING;
    amusant_muse_json_set_send(capture);
}

static void pump(rig_t *r)
{
    uint32_t w;
    for (int guard = 0; guard < 200 && amusant_broker_step(&r->broker, &w); guard++) {
        r->hw.now += w;
    }
}

/* The fake store task: runs the pending load and its completion callback. */
static void finish_load(rig_t *r)
{
    if (!r->load_pending) {
        return;
    }
    r->load_pending = false;
    amusant_store_job_t job = {.id = 1, .kind = AMUSANT_STORE_JOB_LOAD, .source = AMUSANT_SRC_LOCAL_UI};
    amusant_store_job_result_t res;
    amusant_store_run_job(&r->store, &job, &res);
    amusant_muse_store_done(&r->muse, &res);
}

/* Runs a command; returns the error code ("ok" for a result without error, "async" for pending). */
static char g_code[40];
static const char *call(rig_t *r, const char *cmd, const char *params_json, const char *rid, uint64_t gen, char *text, size_t cap)
{
    cJSON *params = params_json ? cJSON_Parse(params_json) : NULL;
    cJSON *res = amusant_muse_json_handle(&r->muse, cmd, params, rid, gen);
    snprintf(g_code, sizeof(g_code), "?");
    if (text && cap) {
        text[0] = 0;
    }
    if (res) {
        if (cJSON_IsTrue(cJSON_GetObjectItem(res, "_async"))) {
            snprintf(g_code, sizeof(g_code), "async");
        } else {
            cJSON *err = cJSON_GetObjectItem(res, "error");
            cJSON *code = err ? cJSON_GetObjectItem(err, "code") : NULL;
            snprintf(g_code, sizeof(g_code), "%s", cJSON_IsString(code) ? code->valuestring : "ok");
            if (text && cap) {
                char *t = cJSON_PrintUnformatted(res);
                snprintf(text, cap, "%s", t ? t : "");
                free(t);
            }
        }
    }
    cJSON_Delete(res);
    cJSON_Delete(params);
    return g_code;
}
#define IS(x) (strcmp(g_code, (x)) == 0)

static const char *res_code(const result_t *x)
{
    static char code[40];
    cJSON *j = cJSON_Parse(x->text);
    cJSON *err = j ? cJSON_GetObjectItem(j, "error") : NULL;
    cJSON *c = err ? cJSON_GetObjectItem(err, "code") : NULL;
    snprintf(code, sizeof(code), "%s", cJSON_IsString(c) ? c->valuestring : (j ? "ok" : "bad_json"));
    cJSON_Delete(j);
    return code;
}

/* A fully enabled rig whose store is already loaded. */
static void rig_ready(rig_t *r, bool rail_allowed, unsigned n, unsigned allow_mask, const char *const *labels)
{
    rig_init(r, rail_allowed, n, allow_mask, labels);
    amusant_muse_set_enabled(&r->muse, true);
    CHECK(amusant_store_load(&r->store) == AMUSANT_OK);
}

static void check_idle(rig_t *r)
{
    CHECK(r->hw.rail_claim == r->hw.rail_release && !r->hw.rail_on);
    CHECK(r->hw.tx_open == r->hw.tx_close && !r->hw.tx_is_open);
    CHECK(r->leases.held == 0);
    for (size_t i = 0; i < AMUSANT_MUSE_SLOTS; i++) {
        CHECK(r->muse.slot[i].state == MUSE_SLOT_FREE);
    }
    CHECK(r->muse_lock.locks == r->muse_lock.unlocks);
    CHECK(r->broker_lock.locks == r->broker_lock.unlocks);
    CHECK(!amusant_broker_busy(&r->broker));
}

/* ======================================================================= tests */

static rig_t g_r;

static void test_registration_matches_dispatch(void)
{
    const amusant_muse_command_def_t *d = amusant_muse_command_defs();
    CHECK(!strcmp(d[0].name, "ir.list") && !strcmp(d[1].name, "ir.send"));
    CHECK(AMUSANT_MUSE_COMMAND_COUNT == 2);
    cJSON *commands = cJSON_CreateObject();
    amusant_muse_advertise(commands);
    int n = 0;
    for (cJSON *c = commands->child; c; c = c->next) {
        n++;
        CHECK(amusant_muse_handles(c->string)); /* every advertised name is dispatched */
        CHECK(cJSON_IsString(cJSON_GetObjectItem(c, "description")));
        CHECK(cJSON_IsObject(cJSON_GetObjectItem(c, "required")) && cJSON_IsObject(cJSON_GetObjectItem(c, "optional")));
    }
    CHECK(n == 2);
    cJSON *snd = cJSON_GetObjectItem(commands, "ir.send");
    cJSON *id = cJSON_GetObjectItem(cJSON_GetObjectItem(snd, "required"), "id");
    CHECK(id && !strcmp(cJSON_GetObjectItem(id, "type")->valuestring, "string"));
    CHECK(cJSON_GetObjectItem(cJSON_GetObjectItem(cJSON_GetObjectItem(commands, "ir.list"), "required"), "id") == NULL);
    /* nothing remote can learn, delete, save, allow or send raw timings */
    const char *no[] = {"ir.learn", "ir.delete", "ir.save", "ir.allow", "ir.raw", "ir.send_raw", "ir.", "ir", "device.health", "", NULL};
    for (int i = 0; no[i]; i++) {
        CHECK(!amusant_muse_handles(no[i]));
    }
    CHECK(!amusant_muse_handles(NULL));
    /* a registered name that is not dispatched would be a bug; so is the converse */
    for (size_t i = 0; i < AMUSANT_MUSE_COMMAND_COUNT; i++) {
        CHECK(cJSON_GetObjectItem(commands, d[i].name) != NULL);
    }
    /* the exact registration delta (printed for docs/v2/ir-muse.md): the two entries joined to a non-empty commands object */
    char *s = cJSON_PrintUnformatted(commands);
    size_t delta = strlen(s) - 2u + 1u; /* without the braces, plus the comma before them */
    printf("MUSE_REGISTRATION_DELTA_BYTES=%zu commands_object_bytes=%zu g0_baseline=2821 feature_on_total=%zu\n", delta,
           strlen(s), 2821u + delta);
    CHECK(2821u + delta <= 7168u); /* target; the hard limit is 8192 */
    free(s);
    cJSON_Delete(commands);
}

static void test_disabled_by_default(void)
{
    rig_t *r = &g_r;
    rig_init(r, true, 3, 0x7, NULL);
    CHECK(!amusant_muse_enabled(&r->muse));
    char t[AMUSANT_MUSE_RESULT_MAX];
    call(r, "ir.list", NULL, "rq1", 1, t, sizeof(t));
    CHECK(IS("disabled"));
    call(r, "ir.send", "{\"id\":\"ir1\"}", "rq2", 1, t, sizeof(t));
    CHECK(IS("disabled"));
    pump(r);
    CHECK(r->nres == 0 && r->loads == 0 && r->hw.physical == 0 && r->hw.tx_sends == 0 && r->broker.count == 0);
    CHECK(r->broker.stats.accepted == 0);
    /* the broker refuses a Muse request itself while the opt-in is off (defence in depth) */
    amusant_request_t req;
    memset(&req, 0, sizeof(req));
    req.id = 77;
    req.source = AMUSANT_SRC_MUSE;
    req.kind = AMUSANT_ACT_IR_SEND;
    req.expires_ms = r->hw.now + 1000;
    strcpy(req.arg.send.record_id, "ir1");
    req.done = amusant_muse_ir_done;
    CHECK(amusant_broker_submit(&r->broker, &req) == AMUSANT_DENIED);
    CHECK(r->hw.tx_sends == 0);
    check_idle(r);
}

static void test_list_loads_store_first(void)
{
    rig_t *r = &g_r;
    static const char *labels[] = {"TV power", "Say \"hi\" \\ end", "Hidden", NULL};
    rig_ready(r, true, 3, 0x3, labels); /* ir1, ir2 allowed; ir3 not */
    memset(&r->store, 0, sizeof(r->store));
    amusant_store_init(&r->store, (amusant_kv_port_t){f_get, f_set, f_erase, f_commit, f_budget, f_used, &r->kv},
                       (amusant_lock_port_t){fl_lock, fl_unlock, &r->ram_lock}, (amusant_lock_port_t){fl_lock, fl_unlock, &r->io_lock});
    char t[AMUSANT_MUSE_RESULT_MAX];
    call(r, "ir.list", NULL, "rq1", 1, t, sizeof(t));
    CHECK(IS("async") && r->loads == 1 && r->nres == 0); /* queued a load; nothing answered yet */
    call(r, "ir.list", NULL, "rq2", 1, t, sizeof(t));
    CHECK(IS("async") && r->loads == 1); /* the one load serves both */
    finish_load(r);
    CHECK(r->nres == 2);
    for (int i = 0; i < 2; i++) {
        cJSON *j = cJSON_Parse(r->res[i].text);
        CHECK(j && cJSON_IsTrue(cJSON_GetObjectItem(j, "ok")));
        cJSON *sig = cJSON_GetObjectItem(cJSON_GetObjectItem(j, "payload"), "signals");
        CHECK(cJSON_GetArraySize(sig) == 2); /* only the allowed records */
        CHECK(!strcmp(cJSON_GetArrayItem(sig, 0)->child->valuestring, "ir1"));
        CHECK(!strcmp(cJSON_GetObjectItem(cJSON_GetArrayItem(sig, 0), "label")->valuestring, "TV power"));
        CHECK(!strcmp(cJSON_GetObjectItem(cJSON_GetArrayItem(sig, 1), "label")->valuestring, "Say \"hi\" \\ end"));
        CHECK(strstr(r->res[i].text, "Hidden") == NULL && strstr(r->res[i].text, "ir3") == NULL);
        CHECK(strstr(r->res[i].text, "address") == NULL && strstr(r->res[i].text, "command\"") == NULL);
        cJSON_Delete(j);
    }
    CHECK(!strcmp(r->res[0].rid, "rq1") && !strcmp(r->res[1].rid, "rq2") && r->res[0].gen == 1);
    /* now loaded: answered at once, no second load */
    call(r, "ir.list", NULL, "rq3", 1, t, sizeof(t));
    CHECK(IS("ok") && r->loads == 1 && strstr(t, "TV power"));
    CHECK(r->hw.physical == 0 && r->hw.tx_sends == 0);
    check_idle(r);
}

static void test_send_flow(void)
{
    rig_t *r = &g_r;
    rig_ready(r, true, 3, 0x5, NULL); /* ir1 and ir3 allowed; ir2 not */
    memset(&r->store, 0, sizeof(r->store));
    amusant_store_init(&r->store, (amusant_kv_port_t){f_get, f_set, f_erase, f_commit, f_budget, f_used, &r->kv},
                       (amusant_lock_port_t){fl_lock, fl_unlock, &r->ram_lock}, (amusant_lock_port_t){fl_lock, fl_unlock, &r->io_lock});
    call(r, "ir.send", "{\"id\":\"ir1\"}", "s1", 7, NULL, 0);
    CHECK(IS("async") && r->loads == 1 && r->hw.physical == 0); /* waits for the load; no hardware yet */
    finish_load(r);
    CHECK(r->nres == 0 && r->broker.count == 1); /* queued with the broker, not run */
    pump(r);
    CHECK(r->nres == 1 && !strcmp(res_code(&r->res[0]), "ok") && strstr(r->res[0].text, "\"status\":\"sent\"") &&
          strstr(r->res[0].text, "\"appliance_state_known\":false"));
    CHECK(r->hw.tx_sends == 1 && r->res[0].gen == 7 && !strcmp(r->res[0].rid, "s1"));
    /* the rate limit (1/s) reuses the broker's: a second send right after is busy, nothing transmitted */
    call(r, "ir.send", "{\"id\":\"ir3\"}", "s2", 7, NULL, 0);
    CHECK(IS("async"));
    pump(r);
    CHECK(r->nres == 2 && !strcmp(res_code(&r->res[1]), "busy") && r->hw.tx_sends == 1);
    r->hw.now += 1100;
    call(r, "ir.send", "{\"id\":\"ir3\"}", "s3", 7, NULL, 0);
    CHECK(IS("async"));
    pump(r);
    CHECK(r->nres == 3 && !strcmp(res_code(&r->res[2]), "ok") && r->hw.tx_sends == 2);
    /* per-record permission off: the resolver refuses; nothing transmitted */
    r->hw.now += 1100;
    call(r, "ir.send", "{\"id\":\"ir2\"}", "s4", 7, NULL, 0);
    CHECK(IS("async"));
    pump(r);
    CHECK(r->nres == 4 && !strcmp(res_code(&r->res[3]), "denied") && r->hw.tx_sends == 2);
    /* unknown id */
    call(r, "ir.send", "{\"id\":\"ir9\"}", "s5", 7, NULL, 0);
    pump(r);
    CHECK(r->nres == 5 && !strcmp(res_code(&r->res[4]), "not_found") && r->hw.tx_sends == 2);
    check_idle(r);
}

static void test_rail_not_allowed_never_transmits(void)
{
    rig_t *r = &g_r;
    rig_ready(r, false, 2, 0x3, NULL);
    call(r, "ir.send", "{\"id\":\"ir1\"}", "n1", 3, NULL, 0);
    CHECK(IS("async"));
    pump(r);
    CHECK(r->nres == 1 && !strcmp(res_code(&r->res[0]), "denied"));
    CHECK(r->hw.physical == 0 && r->hw.tx_sends == 0); /* the IrMuse image has the rail refused */
    check_idle(r);
}

static void test_malformed_and_rejected(void)
{
    rig_t *r = &g_r;
    rig_ready(r, true, 2, 0x3, NULL);
    char big[200];
    memset(big, 'a', sizeof(big));
    big[sizeof(big) - 1] = 0;
    char json[400];
    char rid48[49];
    memset(rid48, 'r', 48);
    rid48[48] = 0;
    struct {
        const char *cmd, *params, *rid;
        const char *want;
    } cases[] = {
        {"ir.send", NULL, "m1", "invalid_params"},                          /* no params */
        {"ir.send", "{}", "m2", "invalid_params"},                          /* no id */
        {"ir.send", "{\"id\":5}", "m3", "invalid_params"},                  /* id not a string */
        {"ir.send", "{\"id\":null}", "m4", "invalid_params"},
        {"ir.send", "{\"id\":\"ir1\",\"repeats\":9}", "m5", "invalid_params"}, /* extra parameter */
        {"ir.send", "{\"id\":\"ir1\",\"raw\":[9000,4500]}", "m6", "invalid_params"}, /* raw timings never */
        {"ir.send", "[\"ir1\"]", "m7", "invalid_params"},                   /* params not an object */
        {"ir.send", "{\"id\":\"\"}", "m8", "invalid_params"},
        {"ir.send", "{\"id\":\"ir0\"}", "m9", "invalid_params"},
        {"ir.send", "{\"id\":\"ir070\"}", "m10", "invalid_params"},          /* leading zero */
        {"ir.send", "{\"id\":\"ir1 \"}", "m11", "invalid_params"},
        {"ir.send", "{\"id\":\"ir1;rm\"}", "m12", "invalid_params"},
        {"ir.send", "{\"id\":\"IR1\"}", "m13", "invalid_params"},
        {"ir.send", "{\"id\":\"ir65536\"}", "m14", "invalid_params"},
        {"ir.list", "{\"id\":\"ir1\"}", "m15", "invalid_params"},           /* list takes none */
        {"ir.list", "[]", "m16", "invalid_params"},
        {"ir.send", "{\"id\":\"ir1\"}", "bad id!", "invalid_request"},       /* request id charset */
        {"ir.send", "{\"id\":\"ir1\"}", "", "invalid_request"},
        {"ir.send", "{\"id\":\"ir1\"}", NULL, "invalid_request"},
        {"ir.send", "{\"id\":\"ir1\"}", rid48, "invalid_request"},          /* 48 > 47 */
        {"ir.learn", "{}", "m20", "unsupported"},
        {"ir.delete", "{\"id\":\"ir1\"}", "m21", "unsupported"},
    };
    char t[AMUSANT_MUSE_RESULT_MAX];
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        call(r, cases[i].cmd, cases[i].params, cases[i].rid, 4, t, sizeof(t));
        if (strcmp(g_code, cases[i].want) != 0) {
            fprintf(stderr, "case %zu (%s %s): got %s want %s\n", i, cases[i].cmd, cases[i].params ? cases[i].params : "-", g_code,
                    cases[i].want);
        }
        CHECK(IS(cases[i].want));
        CHECK(strlen(t) < 260u); /* error results are small */
    }
    /* oversize id */
    snprintf(json, sizeof(json), "{\"id\":\"%s\"}", big);
    call(r, "ir.send", json, "m30", 4, t, sizeof(t));
    CHECK(IS("invalid_params"));
    /* generation 0 */
    call(r, "ir.send", "{\"id\":\"ir1\"}", "m31", 0, t, sizeof(t));
    CHECK(IS("invalid_request"));
    /* malformed JSON never reaches the core: the parser yields NULL params, which has no id */
    CHECK(cJSON_Parse("{\"id\":") == NULL);
    call(r, "ir.send", "{\"id\":", "m32", 4, t, sizeof(t));
    CHECK(IS("invalid_params"));
    /* A non-session gen older than the newest seen */
    call(r, "ir.send", "{\"id\":\"ir1\"}", "m33", 5, t, sizeof(t));
    CHECK(IS("async")); /* newest is now 5 */
    call(r, "ir.send", "{\"id\":\"ir1\"}", "m34", 4, t, sizeof(t));
    CHECK(IS("denied"));
    pump(r);
    r->nres = 0;
    /* every rejected request above left the transmitter alone (only m33 was valid, and it is the one send) */
    CHECK(r->hw.tx_sends == 1);
    int before = r->hw.tx_sends;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        r->hw.now += 1100;
        call(r, cases[i].cmd, cases[i].params, cases[i].rid, 5, t, sizeof(t));
        pump(r);
    }
    CHECK(r->hw.tx_sends == before && r->nres == 0);
    check_idle(r);
}

static void test_duplicate_and_dedup_cache(void)
{
    rig_t *r = &g_r;
    rig_ready(r, true, 2, 0x3, NULL);
    char t[AMUSANT_MUSE_RESULT_MAX];
    call(r, "ir.send", "{\"id\":\"ir1\"}", "d1", 2, t, sizeof(t));
    CHECK(IS("async"));
    call(r, "ir.send", "{\"id\":\"ir1\"}", "d1", 2, t, sizeof(t)); /* same request id while it is queued */
    CHECK(IS("duplicate") && strstr(t, "already running"));
    pump(r);
    CHECK(r->nres == 1 && r->hw.tx_sends == 1);
    call(r, "ir.send", "{\"id\":\"ir1\"}", "d1", 2, t, sizeof(t)); /* same request id after completion */
    CHECK(IS("duplicate") && strstr(t, "already handled"));
    pump(r);
    CHECK(r->nres == 1 && r->hw.tx_sends == 1 && r->muse.stats.duplicates == 2);
    /* the cache is bounded: AMUSANT_MUSE_DEDUP newer entries push d1 out (within its TTL) */
    for (unsigned i = 0; i < AMUSANT_MUSE_DEDUP; i++) {
        char rid[16];
        snprintf(rid, sizeof(rid), "e%u", i);
        r->hw.now += 1100;
        call(r, "ir.send", "{\"id\":\"ir2\"}", rid, 2, t, sizeof(t));
        CHECK(IS("async"));
        pump(r);
    }
    CHECK(r->hw.tx_sends == 1 + (int)AMUSANT_MUSE_DEDUP);
    int seen = 0;
    for (size_t i = 0; i < AMUSANT_MUSE_DEDUP; i++) {
        seen += r->muse.seen[i].used;
    }
    CHECK(seen == (int)AMUSANT_MUSE_DEDUP);
    r->hw.now += 1100;
    call(r, "ir.send", "{\"id\":\"ir1\"}", "d1", 2, t, sizeof(t)); /* evicted: accepted again */
    CHECK(IS("async"));
    pump(r);
    CHECK(r->hw.tx_sends == 2 + (int)AMUSANT_MUSE_DEDUP);
    /* a recent id is still refused; after the TTL it is accepted */
    call(r, "ir.send", "{\"id\":\"ir1\"}", "d1", 2, t, sizeof(t));
    CHECK(IS("duplicate"));
    r->hw.now += AMUSANT_MUSE_DEDUP_MS + 1;
    call(r, "ir.send", "{\"id\":\"ir1\"}", "d1", 2, t, sizeof(t));
    CHECK(IS("async"));
    pump(r);
    check_idle(r);
}

static void test_queue_full(void)
{
    rig_t *r = &g_r;
    rig_ready(r, true, 2, 0x3, NULL);
    char t[AMUSANT_MUSE_RESULT_MAX];
    for (unsigned i = 0; i < AMUSANT_MUSE_SLOTS; i++) {
        char rid[8];
        snprintf(rid, sizeof(rid), "q%u", i);
        call(r, "ir.send", "{\"id\":\"ir1\"}", rid, 2, t, sizeof(t));
        CHECK(IS("async"));
    }
    call(r, "ir.send", "{\"id\":\"ir1\"}", "q9", 2, t, sizeof(t));
    CHECK(IS("busy") && strstr(t, "too many")); /* the fifth finds no slot */
    CHECK(r->hw.physical == 0 && r->nres == 0);
    pump(r);
    /* exactly one result per accepted request; the rate limit lets one transmit */
    CHECK(r->nres == (int)AMUSANT_MUSE_SLOTS && r->hw.tx_sends == 1);
    int busy = 0, ok = 0;
    for (int i = 0; i < r->nres; i++) {
        const char *c = res_code(&r->res[i]);
        busy += !strcmp(c, "busy");
        ok += !strcmp(c, "ok");
    }
    CHECK(ok == 1 && busy == (int)AMUSANT_MUSE_SLOTS - 1);
    check_idle(r);
}

static void test_stale_session_and_disconnect(void)
{
    rig_t *r = &g_r;
    rig_ready(r, true, 2, 0x3, NULL);
    char t[AMUSANT_MUSE_RESULT_MAX];
    call(r, "ir.send", "{\"id\":\"ir1\"}", "st1", 10, t, sizeof(t));
    CHECK(IS("async"));
    amusant_muse_session(&r->muse, 11); /* the Link reconnected before the worker ran */
    pump(r);
    CHECK(r->hw.tx_sends == 0 && r->hw.physical == 0); /* stale queued work never executes */
    CHECK(r->nres == 0 && r->broker.stats.stale == 1); /* and nobody is answered on a dead session */
    /* an old-session request after the new one began is refused at once */
    call(r, "ir.send", "{\"id\":\"ir1\"}", "st2", 10, t, sizeof(t));
    CHECK(IS("denied") && r->hw.tx_sends == 0);
    /* waiting for the load when the session changes: dropped, never run */
    memset(&r->store, 0, sizeof(r->store));
    amusant_store_init(&r->store, (amusant_kv_port_t){f_get, f_set, f_erase, f_commit, f_budget, f_used, &r->kv},
                       (amusant_lock_port_t){fl_lock, fl_unlock, &r->ram_lock}, (amusant_lock_port_t){fl_lock, fl_unlock, &r->io_lock});
    call(r, "ir.send", "{\"id\":\"ir1\"}", "st3", 11, t, sizeof(t));
    CHECK(IS("async"));
    amusant_muse_session(&r->muse, 12);
    finish_load(r);
    pump(r);
    CHECK(r->nres == 0 && r->hw.tx_sends == 0 && r->muse.stats.stale_dropped >= 1);
    /* a late completion on an old generation is not offered to upstream either */
    r->hw.now += 1100;
    call(r, "ir.send", "{\"id\":\"ir1\"}", "st4", 12, t, sizeof(t));
    CHECK(IS("async"));
    pump(r);
    CHECK(r->nres == 1 && r->hw.tx_sends == 1 && r->res[0].gen == 12);
    check_idle(r);
}

static void test_opt_in_turned_off(void)
{
    rig_t *r = &g_r;
    rig_ready(r, true, 2, 0x3, NULL);
    char t[AMUSANT_MUSE_RESULT_MAX];
    call(r, "ir.send", "{\"id\":\"ir1\"}", "o1", 2, t, sizeof(t));
    CHECK(IS("async"));
    amusant_muse_set_enabled(&r->muse, false); /* the owner turns it off before the worker runs */
    pump(r);
    CHECK(r->hw.tx_sends == 0 && r->hw.physical == 0);
    CHECK(r->nres == 1 && !strcmp(res_code(&r->res[0]), "denied")); /* still exactly one completion */
    /* waiting for the store when it is turned off */
    memset(&r->store, 0, sizeof(r->store));
    amusant_store_init(&r->store, (amusant_kv_port_t){f_get, f_set, f_erase, f_commit, f_budget, f_used, &r->kv},
                       (amusant_lock_port_t){fl_lock, fl_unlock, &r->ram_lock}, (amusant_lock_port_t){fl_lock, fl_unlock, &r->io_lock});
    amusant_muse_set_enabled(&r->muse, true);
    call(r, "ir.send", "{\"id\":\"ir1\"}", "o2", 2, t, sizeof(t));
    CHECK(IS("async"));
    amusant_muse_set_enabled(&r->muse, false);
    CHECK(r->nres == 2 && !strcmp(res_code(&r->res[1]), "denied"));
    finish_load(r); /* the load finishes later: nothing more is sent */
    pump(r);
    CHECK(r->nres == 2 && r->hw.tx_sends == 0);
    call(r, "ir.list", NULL, "o3", 2, t, sizeof(t));
    CHECK(IS("disabled"));
    check_idle(r);
}

static void test_store_problems(void)
{
    rig_t *r = &g_r;
    rig_ready(r, true, 2, 0x3, NULL);
    char t[AMUSANT_MUSE_RESULT_MAX];
    /* the store task is busy with another job: the request is refused now, no slot is kept */
    memset(&r->store, 0, sizeof(r->store));
    amusant_store_init(&r->store, (amusant_kv_port_t){f_get, f_set, f_erase, f_commit, f_budget, f_used, &r->kv},
                       (amusant_lock_port_t){fl_lock, fl_unlock, &r->ram_lock}, (amusant_lock_port_t){fl_lock, fl_unlock, &r->io_lock});
    r->load_status = AMUSANT_BUSY;
    call(r, "ir.list", NULL, "p1", 2, t, sizeof(t));
    CHECK(IS("busy"));
    r->load_status = AMUSANT_RESOURCE_LOW;
    call(r, "ir.send", "{\"id\":\"ir1\"}", "p2", 2, t, sizeof(t));
    CHECK(IS("unavailable"));
    CHECK(r->muse.slot[0].state == MUSE_SLOT_FREE && r->nres == 0);
    /* NVS unreadable: the load ends in a non-ready state, one "unavailable" result per request */
    r->load_status = AMUSANT_PENDING;
    r->kv.fail_get = true;
    call(r, "ir.send", "{\"id\":\"ir1\"}", "p3", 2, t, sizeof(t));
    call(r, "ir.list", NULL, "p4", 2, t, sizeof(t));
    finish_load(r);
    CHECK(r->nres == 2 && !strcmp(res_code(&r->res[0]), "unavailable") && !strcmp(res_code(&r->res[1]), "unavailable"));
    CHECK(r->hw.physical == 0);
    /* the load completion never arrives: swept as a timeout, once */
    memset(&r->store, 0, sizeof(r->store));
    amusant_store_init(&r->store, (amusant_kv_port_t){f_get, f_set, f_erase, f_commit, f_budget, f_used, &r->kv},
                       (amusant_lock_port_t){fl_lock, fl_unlock, &r->ram_lock}, (amusant_lock_port_t){fl_lock, fl_unlock, &r->io_lock});
    r->kv.fail_get = false;
    r->nres = 0;
    r->load_pending = false;
    r->muse.load_inflight = false;
    call(r, "ir.send", "{\"id\":\"ir1\"}", "p5", 2, t, sizeof(t));
    CHECK(IS("async"));
    r->hw.now += AMUSANT_MUSE_LOAD_MS + 1;
    call(r, "ir.list", NULL, "p6", 2, t, sizeof(t));
    CHECK(r->nres == 1 && !strcmp(r->res[0].rid, "p5") && !strcmp(res_code(&r->res[0]), "timeout"));
    CHECK(r->hw.physical == 0);
    /* a lock that cannot be taken: a plain busy answer, nothing started */
    r->muse_lock.fail = true;
    call(r, "ir.list", NULL, "p7", 2, t, sizeof(t));
    CHECK(IS("busy"));
    r->muse_lock.fail = false;
    r->load_pending = false;
}

static void test_list_bounds(void)
{
    rig_t *r = &g_r;
    /* worst case: 16 allowed records with 24-byte labels of quotes and backslashes (every byte escapes to two) */
    char labels_buf[16][AMUSANT_STORE_LABEL_MAX + 1];
    const char *labels[17];
    for (int i = 0; i < 16; i++) {
        memset(labels_buf[i], 0, sizeof(labels_buf[i]));
        for (int k = 0; k < (int)AMUSANT_STORE_LABEL_MAX; k++) {
            labels_buf[i][k] = (k % 2) ? '"' : '\\';
        }
        labels[i] = labels_buf[i];
    }
    labels[16] = NULL;
    rig_ready(r, true, 16, 0xFFFF, labels);
    char t[AMUSANT_MUSE_RESULT_MAX];
    call(r, "ir.list", NULL, "b1", 1, t, sizeof(t));
    CHECK(IS("ok") || IS("resource_low") || IS("async"));
    if (IS("ok")) {
        CHECK(strlen(t) < AMUSANT_MUSE_RESULT_MAX);
        cJSON *j = cJSON_Parse(t);
        CHECK(j != NULL);
        cJSON *sig = cJSON_GetObjectItem(cJSON_GetObjectItem(j, "payload"), "signals");
        CHECK(cJSON_GetArraySize(sig) >= 1);
        printf("MUSE_LIST_WORST_CASE_BYTES=%zu entries=%d truncated=%d\n", strlen(t), cJSON_GetArraySize(sig),
               cJSON_IsTrue(cJSON_GetObjectItem(cJSON_GetObjectItem(j, "payload"), "truncated")));
        cJSON_Delete(j);
    }
    check_idle(r);
}

static void test_broker_remote_flag(void)
{
    rig_t *r = &g_r;
    rig_init(r, true, 2, 0x3, NULL);
    amusant_request_t req;
    memset(&req, 0, sizeof(req));
    req.id = 5;
    req.source = AMUSANT_SRC_MUSE;
    req.kind = AMUSANT_ACT_IR_LEARN; /* learning is never remote, whatever the opt-in */
    req.arg.learn.timeout_ms = 5000;
    req.expires_ms = r->hw.now + 1000;
    req.done = amusant_muse_ir_done;
    amusant_broker_set_remote(&r->broker, true);
    CHECK(amusant_broker_submit(&r->broker, &req) == AMUSANT_DENIED);
    CHECK(r->hw.physical == 0);
    CHECK(r->broker.policy.remote_enabled);
    amusant_broker_set_remote(&r->broker, false);
    CHECK(!r->broker.policy.remote_enabled);
}

int main(void)
{
    test_registration_matches_dispatch();
    test_disabled_by_default();
    test_list_loads_store_first();
    test_send_flow();
    test_rail_not_allowed_never_transmits();
    test_malformed_and_rejected();
    test_duplicate_and_dedup_cache();
    test_queue_full();
    test_stale_session_and_disconnect();
    test_opt_in_turned_off();
    test_store_problems();
    test_list_bounds();
    test_broker_remote_flag();
    printf("amusant_muse_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}

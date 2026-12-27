/*
 * Amusant v2: ESP-IDF binding of the learned IR signal store
 * (amusant_store_esp.h). Compiled only with CONFIG_AMUSANT_IR_STORE.
 *
 * NVS: namespace AMUSANT_STORE_NVS_NAMESPACE in the default partition
 * ("nvs", 48 KiB at 0x11000), keys "a", "b" (image slots) and "w" (wipe
 * tombstone). Upstream's owner wipe (owner_data.c) sweeps every entry of
 * that partition outside its keep list, this namespace included; the seam
 * additionally closes the store and erases it first so a failure fails the
 * forget (fail closed).
 *
 * Tasks: every NVS call runs on a task with an internal-RAM stack (flash
 * operations disable the cache): store jobs on the per-job "amusant_st"
 * task, the owner wipe on owner_data's caller. The store state (with its
 * scratch buffers) is one PSRAM allocation on first use; the IR worker
 * (PSRAM stack) only reads its RAM copy through amusant_store_resolve().
 */
#include "amusant_store_esp.h"

#include <string.h>

#include "amusant_ir_esp.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"

static const char *TAG = "amusant_store";

#define RAM_WAIT_MS 100u
#define IO_WAIT_MS 1500u /* a commit under way (NVS may compact a page first) */
#define TASK_PRIORITY 2

typedef struct {
    SemaphoreHandle_t mtx;
    uint32_t wait_ms;
} lock_ctx_t;

static amusant_store_t *s_st;
static StaticSemaphore_t s_ram_buf, s_io_buf;
static lock_ctx_t s_ram_lk, s_io_lk;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile int s_init; /* 0 none, 1 in progress, 2 done */
static volatile bool s_closed; /* an owner change this boot: refused until the restart */

static amusant_store_job_t s_job;
static amusant_store_done_fn s_done;
static void *s_done_ctx;
static volatile bool s_job_busy;

/* ------------------------------------------------------------ NVS port */

static amusant_status_t map_nvs(esp_err_t e)
{
    switch (e) {
    case ESP_OK: return AMUSANT_OK;
    case ESP_ERR_NVS_NOT_FOUND: return AMUSANT_NOT_FOUND;
    case ESP_ERR_NVS_NOT_ENOUGH_SPACE:
    case ESP_ERR_NVS_NO_FREE_PAGES:
    case ESP_ERR_NO_MEM: return AMUSANT_RESOURCE_LOW;
    case ESP_ERR_NVS_INVALID_LENGTH: return AMUSANT_INVALID; /* larger than the buffer */
    default: return AMUSANT_IO_ERROR;
    }
}

static amusant_status_t kv_get(void *ctx, const char *key, void *buf, size_t *len)
{
    (void)ctx;
    nvs_handle_t h;
    esp_err_t e = nvs_open(AMUSANT_STORE_NVS_NAMESPACE, NVS_READONLY, &h);
    if (e != ESP_OK) {
        return map_nvs(e); /* namespace never written: NOT_FOUND */
    }
    e = nvs_get_blob(h, key, buf, len);
    nvs_close(h);
    return map_nvs(e);
}

/* Each write is committed on its own handle; kv_commit has nothing left to do. */
static amusant_status_t kv_set(void *ctx, const char *key, const void *buf, size_t len)
{
    (void)ctx;
    nvs_handle_t h;
    esp_err_t e = nvs_open(AMUSANT_STORE_NVS_NAMESPACE, NVS_READWRITE, &h);
    if (e != ESP_OK) {
        return map_nvs(e);
    }
    e = nvs_set_blob(h, key, buf, len);
    if (e == ESP_OK) {
        e = nvs_commit(h);
    }
    nvs_close(h);
    return map_nvs(e);
}

static amusant_status_t kv_erase(void *ctx, const char *key)
{
    (void)ctx;
    nvs_handle_t h;
    /* Read-only first: opening a never-written namespace to write would create it (an entry). */
    esp_err_t e = nvs_open(AMUSANT_STORE_NVS_NAMESPACE, NVS_READONLY, &h);
    if (e != ESP_OK) {
        return map_nvs(e);
    }
    nvs_close(h);
    e = nvs_open(AMUSANT_STORE_NVS_NAMESPACE, NVS_READWRITE, &h);
    if (e != ESP_OK) {
        return map_nvs(e);
    }
    e = nvs_erase_key(h, key);
    if (e == ESP_OK) {
        e = nvs_commit(h);
    }
    nvs_close(h);
    return map_nvs(e);
}

static amusant_status_t kv_commit(void *ctx)
{
    (void)ctx;
    return AMUSANT_OK;
}

static amusant_status_t kv_budget(void *ctx, size_t entries)
{
    (void)ctx;
    nvs_stats_t s;
    esp_err_t e = nvs_get_stats(NVS_DEFAULT_PART_NAME, &s);
    if (e != ESP_OK) {
        return AMUSANT_IO_ERROR; /* unknown room: refuse */
    }
    if (!amusant_store_budget_ok(s.available_entries, entries)) {
        ESP_LOGW(TAG, "NVS reserve: %u entries available, %u needed; refused", (unsigned)s.available_entries,
                 (unsigned)entries);
        return AMUSANT_RESOURCE_LOW;
    }
    return AMUSANT_OK;
}

static amusant_status_t kv_used(void *ctx, size_t *entries)
{
    (void)ctx;
    *entries = 0;
    nvs_handle_t h;
    esp_err_t e = nvs_open(AMUSANT_STORE_NVS_NAMESPACE, NVS_READONLY, &h);
    if (e == ESP_ERR_NVS_NOT_FOUND) {
        return AMUSANT_OK;
    }
    if (e != ESP_OK) {
        return map_nvs(e);
    }
    e = nvs_get_used_entry_count(h, entries);
    nvs_close(h);
    return map_nvs(e);
}

static const amusant_kv_port_t k_kv = {
    .get = kv_get,
    .set = kv_set,
    .erase = kv_erase,
    .commit = kv_commit,
    .budget = kv_budget,
    .used = kv_used,
    .ctx = NULL,
};

static bool lk_lock(void *ctx)
{
    const lock_ctx_t *l = ctx;
    return xSemaphoreTake(l->mtx, pdMS_TO_TICKS(l->wait_ms)) == pdTRUE;
}

static void lk_unlock(void *ctx)
{
    xSemaphoreGive(((const lock_ctx_t *)ctx)->mtx);
}

/* ------------------------------------------------------------ state */

static bool init_once(void)
{
    portENTER_CRITICAL(&s_mux);
    int st = s_init;
    if (st == 0) {
        s_init = 1;
    }
    portEXIT_CRITICAL(&s_mux);
    if (st == 2) {
        return true;
    }
    if (st == 1) {
        for (int i = 0; i < 100 && s_init == 1; i++) {
            vTaskDelay(1);
        }
        return s_init == 2;
    }
    amusant_store_t *p = heap_caps_calloc(1, sizeof(*p), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) {
        ESP_LOGE(TAG, "no PSRAM for the store state (%u B)", (unsigned)sizeof(*p));
        s_init = 0;
        return false;
    }
    s_ram_lk = (lock_ctx_t){xSemaphoreCreateMutexStatic(&s_ram_buf), RAM_WAIT_MS};
    s_io_lk = (lock_ctx_t){xSemaphoreCreateMutexStatic(&s_io_buf), IO_WAIT_MS};
    amusant_store_init(p, k_kv, (amusant_lock_port_t){lk_lock, lk_unlock, &s_ram_lk},
                       (amusant_lock_port_t){lk_lock, lk_unlock, &s_io_lk});
    s_st = p;
    s_init = 2;
    return true;
}

/* The broker resolves "ir<N>" here (RAM copy; local UI always, Muse only per-record and from task 6). Registration
 * is idempotent (amusant_records_add) and decided by its return value: one that fails is retried on the next store
 * job, like the Tools preview on each open; until then "ir<N>" answers not_found (nothing is sent). */
static void register_resolver(void)
{
    static volatile bool s_registered;
    if (s_registered) {
        return;
    }
    if (amusant_ir_esp_set_records((amusant_record_port_t){amusant_store_resolve, s_st})) {
        s_registered = true;
    } else {
        ESP_LOGW(TAG, "no record slot for the store; ir<N> answers not_found (retried on the next job)");
    }
}

/* ------------------------------------------------------------ jobs */

static void store_task(void *arg)
{
    (void)arg;
    amusant_store_job_result_t res;
    amusant_store_run_job(s_st, &s_job, &res);
    if (s_closed && res.status == AMUSANT_OK && res.kind != AMUSANT_STORE_JOB_LOAD) {
        res.status = AMUSANT_DENIED; /* an owner change ran meanwhile; the wipe follows this commit */
    }
    amusant_store_done_fn done = s_done;
    void *ctx = s_done_ctx;
    if (done) {
        done(ctx, &res);
    }
    portENTER_CRITICAL(&s_mux);
    s_job_busy = false;
    portEXIT_CRITICAL(&s_mux);
    vTaskDeleteWithCaps(NULL);
}

amusant_status_t amusant_store_esp_submit(const amusant_store_job_t *job, amusant_store_done_fn done, void *ctx)
{
    if (!job || job->kind >= AMUSANT_STORE_JOB_COUNT_) {
        return AMUSANT_INVALID;
    }
    if (s_closed) {
        return AMUSANT_DENIED;
    }
    if (!init_once()) {
        return AMUSANT_RESOURCE_LOW;
    }
    register_resolver();
    portENTER_CRITICAL(&s_mux);
    bool busy = s_job_busy;
    if (!busy) {
        s_job_busy = true;
        s_job = *job;
        s_done = done;
        s_done_ctx = ctx;
    }
    portEXIT_CRITICAL(&s_mux);
    if (busy) {
        return AMUSANT_BUSY;
    }
    /* Internal-RAM stack: NVS (flash) operations must not run on a PSRAM stack. */
    if (xTaskCreatePinnedToCoreWithCaps(store_task, "amusant_st", AMUSANT_STORE_TASK_STACK, NULL, TASK_PRIORITY, NULL,
                                        tskNO_AFFINITY, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) != pdPASS) {
        portENTER_CRITICAL(&s_mux);
        s_job_busy = false;
        portEXIT_CRITICAL(&s_mux);
        return AMUSANT_RESOURCE_LOW;
    }
    return AMUSANT_PENDING;
}

size_t amusant_store_esp_list(amusant_store_entry_t *out, size_t cap, amusant_store_state_t *state)
{
    if (s_closed) {
        if (state) {
            *state = AMUSANT_STORE_WIPED;
        }
        return 0;
    }
    if (s_init != 2) {
        if (state) {
            *state = AMUSANT_STORE_UNLOADED;
        }
        return 0;
    }
    return amusant_store_list(s_st, out, cap, state);
}

void amusant_store_esp_status(amusant_store_esp_status_t *out)
{
    memset(out, 0, sizeof(*out));
    out->state = s_closed ? AMUSANT_STORE_WIPED : AMUSANT_STORE_UNLOADED;
    if (s_init != 2) {
        return;
    }
    out->initialized = true;
    out->stats = s_st->stats; /* 32-bit counters, written under the io lock, read here for display only */
    if (s_st->ram.lock(s_st->ram.ctx)) {
        out->state = s_st->state;
        out->count = s_st->img.count;
        out->generation = s_st->img.generation;
        s_st->ram.unlock(s_st->ram.ctx);
    }
}

#if CONFIG_AMUSANT_IR_LEARN_LONG
amusant_status_t amusant_store_esp_read_long(const char *record_id, amusant_source_t source,
                                             amusant_learnlong_frame_t *out)
{
    if (s_closed) {
        return AMUSANT_DENIED;
    }
    if (s_init != 2) {
        return AMUSANT_UNAVAILABLE;
    }
    return amusant_store_read_long(s_st, record_id, source, out);
}

bool amusant_store_esp_load_long_slot(uint8_t proto, uint8_t slot_id, amusant_learnlong_frame_t *out)
{
    if (s_closed || s_init != 2) {
        return false;
    }
    return amusant_store_load_long_slot(s_st, proto, slot_id, out);
}
#endif

bool amusant_owner_forget(const char *why)
{
    s_closed = true; /* first: nothing reads or writes the store from here on */
    bool ok = init_once() ? amusant_store_owner_wipe(s_st) : amusant_store_wipe_kv(&k_kv);
    if (ok) {
        ESP_LOGI(TAG, "owner change (%s): IR records and Muse permissions erased", why ? why : "-");
    } else {
        ESP_LOGE(TAG, "owner change (%s): IR records not all erased; store closed (fail closed)", why ? why : "-");
    }
    return ok;
}

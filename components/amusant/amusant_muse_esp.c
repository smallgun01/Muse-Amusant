/*
 * Amusant v2: ESP-IDF binding of the Muse IR commands (amusant_muse_json.h).
 * Compiled only with CONFIG_AMUSANT_IR_MUSE. The command core
 * (amusant_muse.c) is one PSRAM allocation made on the first Muse command or
 * the first Tools opt-in; it never touches hardware: sends go through the
 * shared broker (amusant_ir_esp_submit), the store load through the store
 * task. The opt-in lives in this state only (RAM): off at every boot.
 */
#include <string.h>

#include "amusant_ir_esp.h"
#include "amusant_muse.h"
#include "amusant_muse_json.h"
#include "amusant_muse_json_internal.h"
#include "amusant_store_esp.h"
#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "amusant_muse";

#define MUSE_LOCK_WAIT_MS 500u

static amusant_muse_t *s_m;
static StaticSemaphore_t s_lock_buf;
static SemaphoreHandle_t s_lock;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile int s_init; /* 0 none, 1 in progress, 2 done */

static bool lk_lock(void *ctx)
{
    (void)ctx;
    return xSemaphoreTake(s_lock, pdMS_TO_TICKS(MUSE_LOCK_WAIT_MS)) == pdTRUE;
}

static void lk_unlock(void *ctx)
{
    (void)ctx;
    xSemaphoreGive(s_lock);
}

static amusant_status_t p_submit(void *ctx, const amusant_request_t *req)
{
    (void)ctx;
    return amusant_ir_esp_submit(req);
}

static size_t p_list(void *ctx, amusant_store_entry_t *out, size_t cap, amusant_store_state_t *state)
{
    (void)ctx;
    return amusant_store_esp_list(out, cap, state);
}

static void on_store_done(void *ctx, const amusant_store_job_result_t *res)
{
    (void)ctx;
    if (s_m) {
        amusant_muse_store_done(s_m, res);
    }
}

static amusant_status_t p_load(void *ctx, uint32_t job_id)
{
    (void)ctx;
    amusant_store_job_t job;
    memset(&job, 0, sizeof(job));
    job.id = job_id;
    job.kind = AMUSANT_STORE_JOB_LOAD;
    job.source = AMUSANT_SRC_LOCAL_UI; /* a read of the store; nothing is written */
    return amusant_store_esp_submit(&job, on_store_done, NULL);
}

static uint32_t p_now(void *ctx)
{
    (void)ctx;
    return amusant_ir_esp_now_ms();
}

static void p_session(void *ctx, uint32_t gen32)
{
    (void)ctx;
    amusant_ir_esp_session_changed(gen32);
}

static void p_set_remote(void *ctx, bool enabled)
{
    (void)ctx;
    amusant_ir_esp_set_remote(enabled);
}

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
    amusant_muse_t *p = heap_caps_calloc(1, sizeof(*p), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!p) {
        ESP_LOGE(TAG, "no PSRAM for the Muse IR state (%u B)", (unsigned)sizeof(*p));
        s_init = 0;
        return false;
    }
    s_lock = xSemaphoreCreateMutexStatic(&s_lock_buf);
    amusant_muse_port_t port = {
        .submit = p_submit,
        .list = p_list,
        .load = p_load,
        .now_ms = p_now,
        .send = amusant_muse_json_port_send,
        .session = p_session,
        .set_remote = p_set_remote,
        .lock = {lk_lock, lk_unlock, NULL},
        .ctx = NULL,
    };
    amusant_muse_init(p, port);
    s_m = p;
    s_init = 2;
    return true;
}

struct cJSON *amusant_muse_command(const char *command, struct cJSON *params, const char *request_id,
                                   uint64_t session_gen, amusant_muse_send_fn send)
{
    amusant_muse_json_set_send(send);
    if (!init_once()) {
        char buf[200];
        amusant_muse_error_json(buf, sizeof(buf), "resource_low", "out of memory");
        return cJSON_Parse(buf);
    }
    return amusant_muse_json_handle(s_m, command, params, request_id, session_gen);
}

void amusant_muse_session_started(uint64_t session_gen)
{
    if (s_init == 2) {
        amusant_muse_session(s_m, session_gen);
    }
}

bool amusant_muse_esp_enabled(void)
{
    return s_init == 2 && amusant_muse_enabled(s_m);
}

void amusant_muse_esp_set_enabled(bool enabled)
{
    if (!enabled && s_init != 2) {
        return; /* never on: nothing to turn off */
    }
    if (init_once()) {
        amusant_muse_set_enabled(s_m, enabled);
        ESP_LOGI(TAG, "Muse IR access %s (this boot only)", enabled ? "ON" : "off");
    }
}

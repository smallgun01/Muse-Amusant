/*
 * Amusant v2: ESP-IDF glue of the Tools page (amusant_tools_menu.h).
 * Compiled only with CONFIG_AMUSANT_TOOLS (which needs CONFIG_AMUSANT_IR_STORE).
 *
 * Ownership: the screen model lives in one PSRAM allocation made on the
 * first open and kept (a late reply never touches freed memory); it is used
 * on the menu's task only. The IR worker and the store task post results to
 * the static mailboxes below under a spinlock; the menu task takes them.
 * The preview frame offered to the broker as record "preview" is a copy
 * under the same spinlock, for the local UI source only.
 */
#include "amusant_tools_menu.h"

#include <string.h>

#include "amusant_ir_esp.h"
#include "amusant_store_esp.h"
#if CONFIG_AMUSANT_IR_MUSE
#include "amusant_muse_json.h"
#endif
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"

static const char *TAG = "amusant_tools";

static amusant_tools_t *s_t;
static bool s_open;
static uint32_t s_next_id = 1;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static bool s_ir_full, s_st_full;
static amusant_reply_t s_ir_box;
static amusant_store_job_result_t s_st_box;
static bool s_have_preview;
static amusant_nec_frame_t s_preview;

/* ------------------------------------------------------------ mailboxes (any task) */

static void on_ir_reply(void *ctx, const amusant_reply_t *r)
{
    (void)ctx;
    portENTER_CRITICAL(&s_mux);
    s_ir_box = *r; /* one operation at a time: a newer reply replaces an untaken one */
    s_ir_full = true;
    portEXIT_CRITICAL(&s_mux);
}

static void on_store_done(void *ctx, const amusant_store_job_result_t *res)
{
    (void)ctx;
    portENTER_CRITICAL(&s_mux);
    s_st_box = *res;
    s_st_full = true;
    portEXIT_CRITICAL(&s_mux);
}

static amusant_status_t preview_resolve(void *ctx, const char *id, amusant_source_t source, amusant_nec_frame_t *out)
{
    (void)ctx;
    if (strcmp(id, AMUSANT_TOOLS_PREVIEW_ID) != 0) {
        return AMUSANT_NOT_FOUND;
    }
    if (source != AMUSANT_SRC_LOCAL_UI) {
        return AMUSANT_DENIED; /* the unsaved preview is the local owner's only */
    }
    portENTER_CRITICAL(&s_mux);
    bool have = s_have_preview;
    *out = s_preview;
    portEXIT_CRITICAL(&s_mux);
    return have ? AMUSANT_OK : AMUSANT_NOT_FOUND;
}

/* ------------------------------------------------------------ port */

static amusant_status_t p_ir_submit(void *ctx, const amusant_request_t *req)
{
    (void)ctx;
    return amusant_ir_esp_submit(req);
}

static amusant_status_t p_ir_cancel(void *ctx, uint32_t id)
{
    (void)ctx;
    return amusant_ir_esp_cancel(id);
}

static amusant_status_t p_store_submit(void *ctx, const amusant_store_job_t *job)
{
    (void)ctx;
    return amusant_store_esp_submit(job, on_store_done, NULL);
}

static size_t p_store_list(void *ctx, amusant_store_entry_t *out, size_t cap, amusant_store_state_t *state)
{
    (void)ctx;
    return amusant_store_esp_list(out, cap, state);
}

static uint32_t p_now(void *ctx)
{
    (void)ctx;
    return amusant_ir_esp_now_ms();
}

#if CONFIG_AMUSANT_IR_MUSE
static bool p_muse_get(void *ctx)
{
    (void)ctx;
    return amusant_muse_esp_enabled();
}

static void p_muse_set(void *ctx, bool on)
{
    (void)ctx;
    amusant_muse_esp_set_enabled(on);
}
#endif

static const amusant_tools_port_t k_port = {
#if CONFIG_AMUSANT_IR_MUSE
    .muse_get = p_muse_get,
    .muse_set = p_muse_set,
#endif
    .ir_submit = p_ir_submit,
    .ir_cancel = p_ir_cancel,
    .store_submit = p_store_submit,
    .store_list = p_store_list,
    .now_ms = p_now,
    .ir_done = on_ir_reply,
    .ir_done_ctx = NULL,
    .ctx = NULL,
};

/* ------------------------------------------------------------ menu task */

static void sync_preview(void)
{
    amusant_nec_frame_t f;
    bool have = s_t && s_open && amusant_tools_preview(s_t, &f);
    portENTER_CRITICAL(&s_mux);
    s_have_preview = have;
    if (have) {
        s_preview = f;
    }
    portEXIT_CRITICAL(&s_mux);
}

static void take_results(void)
{
    amusant_reply_t r = {0};
    amusant_store_job_result_t s = {0};
    portENTER_CRITICAL(&s_mux);
    bool ir = s_ir_full, st = s_st_full;
    if (ir) {
        r = s_ir_box;
    }
    if (st) {
        s = s_st_box;
    }
    s_ir_full = s_st_full = false;
    portEXIT_CRITICAL(&s_mux);
    if (!s_open) {
        return; /* closed: a late result is dropped */
    }
    if (ir) {
        amusant_tools_ir_result(s_t, &r);
    }
    if (st) {
        amusant_tools_store_result(s_t, &s);
    }
    amusant_tools_tick(s_t);
    sync_preview();
}

bool amusant_tools_menu_open(void)
{
    if (!s_t) {
        s_t = heap_caps_calloc(1, sizeof(*s_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_t) {
            ESP_LOGE(TAG, "no PSRAM for the Tools page (%u B)", (unsigned)sizeof(*s_t));
            return false;
        }
    }
    if (!amusant_ir_esp_set_records((amusant_record_port_t){preview_resolve, NULL})) {
        ESP_LOGW(TAG, "no record slot for the preview; Test send answers not_found");
    }
    portENTER_CRITICAL(&s_mux);
    s_ir_full = s_st_full = false; /* anything left from an earlier session is stale */
    s_have_preview = false;
    portEXIT_CRITICAL(&s_mux);
    amusant_tools_open(s_t, &k_port, s_next_id);
    s_open = true;
    return true;
}

bool amusant_tools_menu_key(int key)
{
    if (!s_open) {
        return false;
    }
    take_results();
    bool open = amusant_tools_key(s_t, (amusant_tools_key_t)key);
    if (!open) {
        amusant_tools_menu_close();
    } else {
        sync_preview();
    }
    return open;
}

void amusant_tools_menu_text(amusant_tools_text_t *out)
{
    if (!s_open) {
        memset(out, 0, sizeof(*out));
        return;
    }
    take_results();
    amusant_tools_render(s_t, out);
}

bool amusant_tools_menu_busy(void)
{
    return s_open && amusant_tools_busy(s_t);
}

void amusant_tools_menu_close(void)
{
    if (!s_open) {
        return;
    }
    s_next_id = amusant_tools_close(s_t);
    s_open = false;
    sync_preview();
}

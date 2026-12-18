/*
 * Amusant v2: diagnostic snapshot formatter (host-testable, no ESP-IDF).
 */
#include "amusant_diag.h"

#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* Index = esp_reset_reason_t value (ESP-IDF v6.0.3 esp_system.h). The ESP
 * build checks the order with static asserts in amusant_diag.c. */
static const char *const k_reset_names[] = {
    "unknown", "poweron", "ext", "sw", "panic", "int_wdt", "task_wdt", "wdt",
    "deepsleep", "brownout", "sdio", "usb", "jtag", "efuse", "pwr_glitch", "cpu_lockup",
};

static const char *const k_link_names[AMUSANT_LINK_COUNT_] = {
    "unavailable", "off", "disconnected", "connected",
};

typedef struct {
    uint32_t bit;
    const char *name;
} bit_name_t;

static const bit_name_t k_flag_names[] = {
    {AMUSANT_FLAG_DIAG, "diag"},
    {AMUSANT_FLAG_IR, "ir"},
};

static const bit_name_t k_lease_names[] = {
    {AMUSANT_LEASE_IR_RX, "ir_rx"},
    {AMUSANT_LEASE_IR_TX, "ir_tx"},
    {AMUSANT_LEASE_RAIL_5V, "rail_5v"},
    {AMUSANT_LEASE_AUDIO_EXCL, "audio_excl"},
    {AMUSANT_LEASE_MOTION, "motion"},
    {AMUSANT_LEASE_UI_TOOL, "ui_tool"},
};

const char *amusant_diag_reset_name(int reset_reason)
{
    if (reset_reason < 0 || (size_t)reset_reason >= sizeof(k_reset_names) / sizeof(k_reset_names[0])) {
        return "invalid";
    }
    return k_reset_names[reset_reason];
}

uint32_t amusant_diag_signed_app_len(uint32_t unsigned_len, uint32_t sig_block_len, bool pad_to_sector)
{
    const uint32_t sector = 4096u;
    uint32_t len = unsigned_len;
    if (pad_to_sector && (len % sector) != 0) {
        uint32_t pad = sector - (len % sector);
        if (len > UINT32_MAX - pad) {
            return 0;
        }
        len += pad;
    }
    if (len > UINT32_MAX - sig_block_len) {
        return 0;
    }
    return len + sig_block_len;
}

bool amusant_diag_wired_source(bool not_wireless, const char *task_name)
{
    return not_wireless && task_name != NULL && strcmp(task_name, AMUSANT_WIRED_CONSOLE_TASK) == 0;
}

const char *amusant_diag_link_name(amusant_link_state_t link)
{
    if ((int)link < 0 || link >= AMUSANT_LINK_COUNT_) {
        return k_link_names[AMUSANT_LINK_UNAVAILABLE];
    }
    return k_link_names[link];
}

typedef struct {
    char *out;
    size_t cap;
    size_t len;
    bool overflow;
} writer_t;

#if defined(__GNUC__)
__attribute__((format(printf, 2, 3)))
#endif
static void put(writer_t *w, const char *fmt, ...)
{
    if (w->overflow) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(w->out + w->len, w->cap - w->len, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= w->cap - w->len) {
        w->overflow = true;
        return;
    }
    w->len += (size_t)n;
}

static void put_heap(writer_t *w, const char *key, const amusant_heap_stat_t *h)
{
    if (!h->valid) {
        put(w, ",\"%s\":null", key);
        return;
    }
    put(w, ",\"%s\":{\"free\":%" PRIu32 ",\"largest\":%" PRIu32 ",\"min\":%" PRIu32 "}", key, h->free, h->largest,
        h->minimum);
}

static void put_names(writer_t *w, const char *key, uint32_t mask, uint32_t known, const bit_name_t *t, size_t count)
{
    put(w, ",\"%s\":[", key);
    bool first = true;
    for (size_t i = 0; i < count; i++) {
        if (mask & t[i].bit) {
            put(w, first ? "\"%s\"" : ",\"%s\"", t[i].name);
            first = false;
        }
    }
    if (mask & ~known) {
        put(w, "%s", first ? "\"other\"" : ",\"other\"");
    }
    put(w, "]");
}

int amusant_diag_format(const amusant_diag_snapshot_t *s, char *out, size_t cap)
{
    if (out && cap > 0) {
        out[0] = '\0';
    }
    if (!s || !out || cap == 0) {
        return -1;
    }
    writer_t w = {.out = out, .cap = cap, .len = 0, .overflow = false};
    put(&w, "{\"v\":%d,\"t_ms\":%" PRIu64 ",\"reset\":\"%s\",\"link\":\"%s\"", AMUSANT_DIAG_SCHEMA, s->uptime_ms,
        amusant_diag_reset_name(s->reset_reason), amusant_diag_link_name(s->link));
    put_names(&w, "flags", s->flags, AMUSANT_FLAG_KNOWN_MASK_, k_flag_names, sizeof(k_flag_names) / sizeof(k_flag_names[0]));
    put_names(&w, "leases", s->leases, AMUSANT_LEASE_KNOWN_MASK_, k_lease_names,
              sizeof(k_lease_names) / sizeof(k_lease_names[0]));
    if (s->app.valid) {
        uint32_t free_bytes = s->app.slot_size > s->app.image_len ? s->app.slot_size - s->app.image_len : 0;
        put(&w, ",\"app\":{\"len\":%" PRIu32 ",\"slot\":%" PRIu32 ",\"free\":%" PRIu32 "}", s->app.image_len,
            s->app.slot_size, free_bytes);
    } else {
        put(&w, ",\"app\":null");
    }
    put_heap(&w, "int", &s->internal);
    put_heap(&w, "dma", &s->dma);
    put_heap(&w, "psram", &s->psram);
    put(&w, "}");
    if (w.overflow) {
        out[0] = '\0';
        return -1;
    }
    return (int)w.len;
}

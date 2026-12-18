/*
 * Amusant v2: diagnostic snapshot collection and the wired console word.
 * Compiled only with CONFIG_AMUSANT_DIAG (components/amusant/CMakeLists.txt).
 */
#include "amusant_diag.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_image_format.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#if CONFIG_AMUSANT_IR
#include "amusant_ir_esp.h"
#endif

#if CONFIG_SECURE_BOOT || CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT
#if CONFIG_SECURE_SIGNED_APPS_RSA_SCHEME || CONFIG_SECURE_SIGNED_APPS_ECDSA_V2_SCHEME
#include "rom/secure_boot.h" /* ets_secure_boot_signature_t: the 4 KiB signature sector */
#define AMUSANT_SIG_BLOCK_LEN ((uint32_t)sizeof(ets_secure_boot_signature_t))
#define AMUSANT_SIG_PAD_TO_SECTOR true
#else
#error "amusant_diag: signed app length is implemented for the RSA and ECDSA-v2 signing schemes only"
#endif
#else
#define AMUSANT_SIG_BLOCK_LEN 0u /* unsigned apps: nothing appended */
#define AMUSANT_SIG_PAD_TO_SECTOR false
#endif

/* The formatter's reset-name table is indexed by these values (all 16). */
_Static_assert(ESP_RST_UNKNOWN == 0, "reset table");
_Static_assert(ESP_RST_POWERON == 1, "reset table");
_Static_assert(ESP_RST_EXT == 2, "reset table");
_Static_assert(ESP_RST_SW == 3, "reset table");
_Static_assert(ESP_RST_PANIC == 4, "reset table");
_Static_assert(ESP_RST_INT_WDT == 5, "reset table");
_Static_assert(ESP_RST_TASK_WDT == 6, "reset table");
_Static_assert(ESP_RST_WDT == 7, "reset table");
_Static_assert(ESP_RST_DEEPSLEEP == 8, "reset table");
_Static_assert(ESP_RST_BROWNOUT == 9, "reset table");
_Static_assert(ESP_RST_SDIO == 10, "reset table");
_Static_assert(ESP_RST_USB == 11, "reset table");
_Static_assert(ESP_RST_JTAG == 12, "reset table");
_Static_assert(ESP_RST_EFUSE == 13, "reset table");
_Static_assert(ESP_RST_PWR_GLITCH == 14, "reset table");
_Static_assert(ESP_RST_CPU_LOCKUP == 15, "reset table");

static void heap_stat(amusant_heap_stat_t *h, uint32_t caps)
{
    /* heap_caps_get_total_size is 0 when no heap has these capabilities. */
    h->valid = heap_caps_get_total_size(caps) > 0;
    if (!h->valid) {
        return;
    }
    h->free = (uint32_t)heap_caps_get_free_size(caps);
    h->largest = (uint32_t)heap_caps_get_largest_free_block(caps);
    h->minimum = (uint32_t)heap_caps_get_minimum_free_size(caps);
}

static void app_stat(amusant_app_stat_t *a)
{
    a->valid = false;
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (!running) {
        return;
    }
    const esp_partition_pos_t pos = {.offset = running->address, .size = running->size};
    esp_image_metadata_t md;
    memset(&md, 0, sizeof(md));
    /* Reads segment headers only (no hash or signature check). Its image_len is the
     * unsigned length (ESP-IDF v6.0.3 esp_image_format.c process_appended_hash_and_sig);
     * the signature sector is added here so app.len/app.free are signed bytes. */
    if (esp_image_get_metadata(&pos, &md) != ESP_OK) {
        return;
    }
    uint32_t signed_len = amusant_diag_signed_app_len(md.image_len, AMUSANT_SIG_BLOCK_LEN, AMUSANT_SIG_PAD_TO_SECTOR);
    if (signed_len == 0) {
        return;
    }
    a->image_len = signed_len;
    a->slot_size = running->size;
    a->valid = true;
}

void amusant_diag_collect(amusant_diag_snapshot_t *s, amusant_link_state_t link)
{
    memset(s, 0, sizeof(*s));
    s->uptime_ms = (uint64_t)(esp_timer_get_time() / 1000);
    s->reset_reason = (int)esp_reset_reason();
    s->link = link;
    s->flags = 0;
#if CONFIG_AMUSANT_DIAG
    s->flags |= AMUSANT_FLAG_DIAG;
#endif
#if CONFIG_AMUSANT_IR
    s->flags |= AMUSANT_FLAG_IR;
    s->leases = amusant_ir_esp_leases(); /* 0 until the IR service is first used */
#else
    s->leases = 0;
#endif
    app_stat(&s->app);
    heap_stat(&s->internal, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    heap_stat(&s->dma, MALLOC_CAP_DMA);
    heap_stat(&s->psram, MALLOC_CAP_SPIRAM);
}

bool amusant_diag_console(const char *line, bool wired, amusant_link_state_t link)
{
    if (!line || strcmp(line, AMUSANT_DIAG_WORD) != 0) {
        return false;
    }
    /* Positive check: the wireless flag alone is not enough, because upstream's
     * ble_console() runs allow-listed lines on the NimBLE host with it false. */
    if (!amusant_diag_wired_source(wired, pcTaskGetName(NULL))) {
        printf("@" AMUSANT_DIAG_WORD " error wired-only\n");
        fflush(stdout);
        return true;
    }
    /* Collect before allocating so the buffer is not counted in the snapshot. */
    amusant_diag_snapshot_t snap;
    amusant_diag_collect(&snap, link);
    char *buf = malloc(AMUSANT_DIAG_LINE_MAX);
    if (!buf) {
        printf("@" AMUSANT_DIAG_WORD " error no-memory\n");
        fflush(stdout);
        return true;
    }
    if (amusant_diag_format(&snap, buf, AMUSANT_DIAG_LINE_MAX) < 0) {
        printf("@" AMUSANT_DIAG_WORD " error format\n");
    } else {
        printf("@" AMUSANT_DIAG_WORD " %s\n", buf);
    }
    fflush(stdout);
    free(buf);
    return true;
}

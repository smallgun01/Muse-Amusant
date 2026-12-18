/*
 * Host unit tests for components/amusant/amusant_diag_format.c.
 * Build and run: python tests/v2/run_host_c_tests.py
 * Plain C11 + asserts; no ESP-IDF, no fakes of the code under test.
 */
#include "amusant_diag.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures;
static int g_checks;
#define CHECK(cond)                                                              \
    do {                                                                         \
        g_checks++;                                                              \
        if (!(cond)) {                                                           \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            g_failures++;                                                        \
        }                                                                        \
    } while (0)

static amusant_heap_stat_t heap(uint32_t f, uint32_t l, uint32_t m)
{
    amusant_heap_stat_t h = {true, f, l, m};
    return h;
}

static amusant_diag_snapshot_t typical(void)
{
    amusant_diag_snapshot_t s;
    memset(&s, 0, sizeof(s));
    s.uptime_ms = 61234;
    s.reset_reason = 1; /* poweron */
    s.link = AMUSANT_LINK_CONNECTED;
    s.flags = AMUSANT_FLAG_DIAG;
    s.leases = 0;
    s.app.valid = true;
    s.app.image_len = 2297856;
    s.app.slot_size = 0x3E0000;
    s.internal = heap(41000, 30000, 20000);
    s.dma = heap(35000, 20000, 18000);
    s.psram = heap(6000000, 4000000, 5000000);
    return s;
}

/* The longest possible snapshot: every field at its longest printed form.
 * app.len, app.slot and app.free all print 10 digits (len 1,000,000,000,
 * slot UINT32_MAX, free 3,294,967,295); free can only reach 10 digits when
 * len <= slot, so len and free cannot both exceed this. 440 since G1 task 4
 * added the "ir" flag name (+5 bytes); 435 before. */
#define WORST_CASE_LEN 440

static amusant_diag_snapshot_t worst_case(void)
{
    amusant_diag_snapshot_t s;
    memset(&s, 0, sizeof(s));
    s.uptime_ms = UINT64_MAX;
    s.reset_reason = 15; /* cpu_lockup, the longest reset name (10 chars, tied with pwr_glitch) */
    s.link = AMUSANT_LINK_DISCONNECTED; /* "disconnected" (12 chars) is the longest link name */
    s.flags = UINT32_MAX;
    s.leases = UINT32_MAX;
    s.app.valid = true;
    s.app.image_len = 1000000000u;
    s.app.slot_size = UINT32_MAX;
    s.internal = heap(UINT32_MAX, UINT32_MAX, UINT32_MAX);
    s.dma = heap(UINT32_MAX, UINT32_MAX, UINT32_MAX);
    s.psram = heap(UINT32_MAX, UINT32_MAX, UINT32_MAX);
    return s;
}

static void test_typical_exact(void)
{
    amusant_diag_snapshot_t s = typical();
    char buf[AMUSANT_DIAG_LINE_MAX];
    int n = amusant_diag_format(&s, buf, sizeof(buf));
    const char *want =
        "{\"v\":1,\"t_ms\":61234,\"reset\":\"poweron\",\"link\":\"connected\",\"flags\":[\"diag\"],\"leases\":[],"
        "\"app\":{\"len\":2297856,\"slot\":4063232,\"free\":1765376},"
        "\"int\":{\"free\":41000,\"largest\":30000,\"min\":20000},"
        "\"dma\":{\"free\":35000,\"largest\":20000,\"min\":18000},"
        "\"psram\":{\"free\":6000000,\"largest\":4000000,\"min\":5000000}}";
    CHECK(n == (int)strlen(want));
    CHECK(strcmp(buf, want) == 0);
}

static void test_unavailable_sections_are_null(void)
{
    amusant_diag_snapshot_t s = typical();
    s.app.valid = false;
    s.psram.valid = false;
    s.link = AMUSANT_LINK_UNAVAILABLE;
    s.flags = 0;
    char buf[AMUSANT_DIAG_LINE_MAX];
    CHECK(amusant_diag_format(&s, buf, sizeof(buf)) > 0);
    CHECK(strstr(buf, "\"app\":null") != NULL);
    CHECK(strstr(buf, "\"psram\":null}") != NULL);
    CHECK(strstr(buf, "\"link\":\"unavailable\"") != NULL);
    CHECK(strstr(buf, "\"flags\":[]") != NULL);
}

static void test_worst_case_fits(void)
{
    amusant_diag_snapshot_t s = worst_case();
    char buf[AMUSANT_DIAG_LINE_MAX];
    int n = amusant_diag_format(&s, buf, sizeof(buf));
    CHECK(n == WORST_CASE_LEN);
    CHECK(n + 1 <= AMUSANT_DIAG_LINE_MAX); /* fits with its NUL */
    CHECK(strstr(buf, "\"leases\":[\"ir_rx\",\"ir_tx\",\"rail_5v\",\"audio_excl\",\"motion\",\"ui_tool\",\"other\"]") != NULL);
    CHECK(strstr(buf, "\"flags\":[\"diag\",\"ir\",\"other\"]") != NULL);
    CHECK(strstr(buf, "\"app\":{\"len\":1000000000,\"slot\":4294967295,\"free\":3294967295}") != NULL);
    printf("worst-case snapshot: %d bytes (limit %d incl. NUL)\n", n, AMUSANT_DIAG_LINE_MAX);
}

/* No snapshot is longer than the worst case: lengthening any single app field
 * is impossible without shortening another, and the other fields are already
 * at their maximum printed width. Check the neighbours of the boundary. */
static void test_no_longer_app_combination(void)
{
    static const uint32_t lens[] = {0u, 9u, 999999999u, 1000000000u, 3000000000u, UINT32_MAX - 1u, UINT32_MAX};
    static const uint32_t slots[] = {0u, 999999999u, 1000000000u, 1999999999u, 2000000000u, UINT32_MAX};
    for (size_t i = 0; i < sizeof(lens) / sizeof(lens[0]); i++) {
        for (size_t j = 0; j < sizeof(slots) / sizeof(slots[0]); j++) {
            amusant_diag_snapshot_t s = worst_case();
            s.app.image_len = lens[i];
            s.app.slot_size = slots[j];
            char buf[AMUSANT_DIAG_LINE_MAX];
            int n = amusant_diag_format(&s, buf, sizeof(buf));
            CHECK(n > 0 && n <= WORST_CASE_LEN);
        }
    }
}

static void test_signed_app_len(void)
{
    /* The G0 Diag image: unsigned 2,293,760 B (already 4 KiB aligned) + 4,096 B sector. */
    CHECK(amusant_diag_signed_app_len(2293760u, 4096u, true) == 2297856u);
    /* Unaligned: padded up to the next 4 KiB boundary first. */
    CHECK(amusant_diag_signed_app_len(2293761u, 4096u, true) == 2301952u);
    CHECK(amusant_diag_signed_app_len(1u, 4096u, true) == 8192u);
    /* ECDSA v1 style: block appended without padding; unsigned: unchanged. */
    CHECK(amusant_diag_signed_app_len(1000u, 68u, false) == 1068u);
    CHECK(amusant_diag_signed_app_len(2293760u, 0u, false) == 2293760u);
    /* Overflow -> 0 (app section reported as null). */
    CHECK(amusant_diag_signed_app_len(UINT32_MAX, 4096u, true) == 0u);
    CHECK(amusant_diag_signed_app_len(UINT32_MAX - 4095u, 4096u, true) == 0u);
    CHECK(amusant_diag_signed_app_len(UINT32_MAX - 8191u, 4096u, true) == UINT32_MAX - 4095u);
    /* Slot free with the signed length matches the build-side report (1,765,376 B). */
    amusant_diag_snapshot_t s = typical();
    s.app.image_len = amusant_diag_signed_app_len(2293760u, 4096u, true);
    char buf[AMUSANT_DIAG_LINE_MAX];
    CHECK(amusant_diag_format(&s, buf, sizeof(buf)) > 0);
    CHECK(strstr(buf, "\"app\":{\"len\":2297856,\"slot\":4063232,\"free\":1765376}") != NULL);
}

static void test_wired_source(void)
{
    CHECK(amusant_diag_wired_source(true, AMUSANT_WIRED_CONSOLE_TASK));
    CHECK(amusant_diag_wired_source(true, "muse_serial"));
    CHECK(!amusant_diag_wired_source(false, "muse_serial"));  /* Nordic UART line on the input task's flag */
    CHECK(!amusant_diag_wired_source(true, "nimble_host"));   /* ble_console(): flag false, wrong task */
    CHECK(!amusant_diag_wired_source(true, "muse_input"));
    CHECK(!amusant_diag_wired_source(true, "muse_serial2"));
    CHECK(!amusant_diag_wired_source(true, "muse_seria"));
    CHECK(!amusant_diag_wired_source(true, ""));
    CHECK(!amusant_diag_wired_source(true, NULL));
}

static void test_every_short_cap_fails_closed(void)
{
    amusant_diag_snapshot_t s = worst_case();
    char ref[AMUSANT_DIAG_LINE_MAX];
    int n = amusant_diag_format(&s, ref, sizeof(ref));
    CHECK(n > 0);
    /* cap 1..n: too small (needs n + 1). Canary bytes after cap must stay. */
    for (size_t cap = 1; cap <= (size_t)n; cap++) {
        char buf[AMUSANT_DIAG_LINE_MAX + 8];
        memset(buf, 'X', sizeof(buf));
        int r = amusant_diag_format(&s, buf, cap);
        CHECK(r == -1);
        CHECK(buf[0] == '\0');
        for (size_t i = cap; i < sizeof(buf); i++) {
            if (buf[i] != 'X') {
                CHECK(!"wrote past cap");
                break;
            }
        }
    }
    char exact[AMUSANT_DIAG_LINE_MAX];
    CHECK(amusant_diag_format(&s, exact, (size_t)n + 1) == n);
    CHECK(strcmp(exact, ref) == 0);
}

static void test_null_and_zero(void)
{
    amusant_diag_snapshot_t s = typical();
    char buf[8] = "abc";
    CHECK(amusant_diag_format(NULL, buf, sizeof(buf)) == -1);
    CHECK(buf[0] == '\0');
    CHECK(amusant_diag_format(&s, NULL, 100) == -1);
    buf[0] = 'Z';
    CHECK(amusant_diag_format(&s, buf, 0) == -1);
    CHECK(buf[0] == 'Z'); /* cap 0: nothing written */
}

static void test_names_from_fixed_tables(void)
{
    CHECK(strcmp(amusant_diag_reset_name(0), "unknown") == 0);
    CHECK(strcmp(amusant_diag_reset_name(3), "sw") == 0);
    CHECK(strcmp(amusant_diag_reset_name(15), "cpu_lockup") == 0);
    CHECK(strcmp(amusant_diag_reset_name(16), "invalid") == 0);
    CHECK(strcmp(amusant_diag_reset_name(-1), "invalid") == 0);
    CHECK(strcmp(amusant_diag_link_name(AMUSANT_LINK_OFF), "off") == 0);
    CHECK(strcmp(amusant_diag_link_name((amusant_link_state_t)99), "unavailable") == 0);
}

/* Randomized bounds check: any snapshot formats within the limit and only uses
 * the JSON structure characters and table names (no free text can appear). */
static uint64_t g_rng = 0x9E3779B97F4A7C15ull;
static uint32_t rnd32(void)
{
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 7;
    g_rng ^= g_rng << 17;
    return (uint32_t)(g_rng >> 16);
}

static void test_randomized_bounds(void)
{
    for (int i = 0; i < 200; i++) {
        amusant_diag_snapshot_t s;
        memset(&s, 0, sizeof(s));
        s.uptime_ms = ((uint64_t)rnd32() << 32) | rnd32();
        s.reset_reason = (int)(rnd32() % 40) - 10;
        s.link = (amusant_link_state_t)(rnd32() % 8);
        s.flags = rnd32();
        s.leases = rnd32();
        s.app.valid = rnd32() & 1;
        s.app.image_len = rnd32();
        s.app.slot_size = rnd32();
        s.internal = heap(rnd32(), rnd32(), rnd32());
        s.internal.valid = rnd32() & 1;
        s.dma = heap(rnd32(), rnd32(), rnd32());
        s.dma.valid = rnd32() & 1;
        s.psram = heap(rnd32(), rnd32(), rnd32());
        s.psram.valid = rnd32() & 1;
        char buf[AMUSANT_DIAG_LINE_MAX];
        int n = amusant_diag_format(&s, buf, sizeof(buf));
        CHECK(n > 0 && n < AMUSANT_DIAG_LINE_MAX);
        CHECK(buf[0] == '{' && buf[n - 1] == '}');
        int depth = 0;
        for (int k = 0; k < n; k++) {
            char c = buf[k];
            int ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '"' || c == ':' ||
                     c == ',' || c == '{' || c == '}' || c == '[' || c == ']';
            if (!ok) {
                CHECK(!"unexpected character");
                break;
            }
            if (c == '{' || c == '[') depth++;
            if (c == '}' || c == ']') depth--;
            CHECK(depth >= 0);
        }
        CHECK(depth == 0);
        if (s.app.valid && s.app.image_len > s.app.slot_size) {
            CHECK(strstr(buf, ",\"free\":0}") != NULL); /* no unsigned wrap */
        }
    }
}

int main(void)
{
    test_typical_exact();
    test_unavailable_sections_are_null();
    test_worst_case_fits();
    test_no_longer_app_combination();
    test_every_short_cap_fails_closed();
    test_null_and_zero();
    test_names_from_fixed_tables();
    test_randomized_bounds();
    test_signed_app_len();
    test_wired_source();
    if (g_failures) {
        fprintf(stderr, "amusant_diag_test: %d of %d checks failed\n", g_failures, g_checks);
        return 1;
    }
    printf("amusant_diag_test: 10 test functions, %d checks, 0 failures\n", g_checks);
    return 0;
}

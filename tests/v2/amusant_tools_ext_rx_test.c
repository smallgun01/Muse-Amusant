/*
 * Host tests for the Tools page of the external IR receiver (CONFIG_AMUSANT_IR_EXT_RX, task 23): the "Learn (ext)" row, its
 * learn screen with the 30 cm guidance, and the result texts. Build and run: python tests/v2/run_host_c_tests.py (compiled
 * with -DCONFIG_AMUSANT_IR_EXT_RX=1).
 *
 * It includes the fixtures of amusant_tools_test.c (real store on an in-memory namespace, fake IR and store ports) and runs
 * only its own tests: the base suite addresses list rows by position, and the gate adds a row, so the base suite stays a
 * gate-off test (the gate-off build is the one the default images carry).
 */
#define main tools_base_main /* the included file's main is renamed and not called: unused-function warnings are not errors for it */
#include "amusant_tools_test.c"
#undef main

#if !CONFIG_AMUSANT_IR_EXT_RX
#error "this test is built with the external receiver gate on"
#endif

/* The list row, as the owner sees it: "Learn new", then "Learn (ext)". */
static void test_ext_row_and_its_request(void)
{
    store_boot(true);
    open_tools(1);
    to_list();
    CHECK(shows("Learn new") && shows("Learn (ext)"));
    CHECK(strstr(render(), "> Learn new\n  Learn (ext)") != NULL);
    CHECK(AMUSANT_TOOLS_MAX_ITEMS == AMUSANT_STORE_CAPACITY + 5u);
    g_t.cursor = 1;
    CHECK(!strcmp(render() ? g_txt.select : "", "Learn"));
    key(AMUSANT_TOOLS_KEY_SELECT); /* Learn (ext) */
    CHECK(g_t.screen == AMUSANT_TOOLS_LEARNING && g_f.submits == 1 && g_f.req_pending);
    CHECK(g_f.last_req.kind == AMUSANT_ACT_IR_LEARN_EXT && g_f.last_req.source == AMUSANT_SRC_LOCAL_UI);
    CHECK(g_f.last_req.arg.learn.timeout_ms == AMUSANT_TOOLS_LEARN_MS);
    /* the learn screen carries the vendor guidance: 30 cm or more, aimed at the receiver; the built-in one is unchanged */
    CHECK(shows("ext receiver") && shows("30 cm or more") && shows("1 key") && shows("s left") && shows("Cancel"));
    CHECK(!shows("Jellii"));
    /* a learned frame goes to the same preview and the same local Save */
    reply(AMUSANT_OK, &k_frame);
    CHECK(g_t.screen == AMUSANT_TOOLS_PREVIEW && shows("NEC standard"));
    key(AMUSANT_TOOLS_KEY_SELECT); /* Save */
    deliver_job();
    CHECK(g_t.screen == AMUSANT_TOOLS_RESULT && shows("Saved as"));
    key(AMUSANT_TOOLS_KEY_SELECT);
    CHECK(g_t.screen == AMUSANT_TOOLS_IR_LIST);
    /* the built-in learn still asks for the built-in request and shows its own text */
    g_t.cursor = 0;
    key(AMUSANT_TOOLS_KEY_SELECT);
    CHECK(g_f.last_req.kind == AMUSANT_ACT_IR_LEARN && shows("Jellii") && !shows("ext receiver"));
    reply(AMUSANT_CANCELLED, NULL);
    CHECK(g_t.screen == AMUSANT_TOOLS_RESULT);
}

static void test_ext_results(void)
{
    store_boot(true);
    open_tools(1);
    to_list();
    static const struct {
        amusant_status_t st;
        const char *line1, *line2;
    } k_cases[] = {
        {AMUSANT_UNSUPPORTED, "Long frame", "Not supported"}, /* a long frame was seen: learned long frames are task 24 */
        {AMUSANT_TIMEOUT, "No signal", NULL},
        {AMUSANT_INVALID, "Not NEC", NULL},
        {AMUSANT_CANCELLED, "Cancelled", NULL},
        {AMUSANT_PREEMPTED, "Audio busy", NULL},
        {AMUSANT_IO_ERROR, "IR error", NULL},
        {AMUSANT_DENIED, "Not allowed", "IR power off"},
    };
    for (unsigned i = 0; i < sizeof(k_cases) / sizeof(k_cases[0]); i++) {
        g_t.cursor = 1;
        key(AMUSANT_TOOLS_KEY_SELECT); /* Learn (ext) */
        CHECK(g_t.screen == AMUSANT_TOOLS_LEARNING);
        reply(k_cases[i].st, NULL);
        CHECK(g_t.screen == AMUSANT_TOOLS_RESULT && !g_t.have_preview);
        CHECK(shows(k_cases[i].line1) && (!k_cases[i].line2 || shows(k_cases[i].line2)));
        key(AMUSANT_TOOLS_KEY_SELECT); /* OK */
        CHECK(g_t.screen == AMUSANT_TOOLS_IR_LIST);
    }
    /* an immediate refusal never reaches the learn screen */
    g_f.submit_answer = AMUSANT_BUSY;
    g_t.cursor = 1;
    key(AMUSANT_TOOLS_KEY_SELECT);
    CHECK(g_t.screen == AMUSANT_TOOLS_RESULT && shows("Busy, retry") && !amusant_tools_busy(&g_t));
    key(AMUSANT_TOOLS_KEY_SELECT);
    g_f.submit_answer = AMUSANT_PENDING;
}

static void test_ext_cancel_close_and_watchdog(void)
{
    store_boot(true);
    open_tools(1);
    to_list();
    g_t.cursor = 1;
    key(AMUSANT_TOOLS_KEY_SELECT);
    CHECK(amusant_tools_busy(&g_t));
    key(AMUSANT_TOOLS_KEY_SELECT); /* Cancel */
    CHECK(g_f.cancels == 1 && g_f.last_cancel == g_f.last_req.id && shows("Cancelling"));
    reply(AMUSANT_CANCELLED, NULL);
    CHECK(g_t.screen == AMUSANT_TOOLS_RESULT && shows("Cancelled"));
    key(AMUSANT_TOOLS_KEY_SELECT);
    /* closing the menu during an external learn cancels it, and a late reply is dropped */
    g_t.cursor = 1;
    key(AMUSANT_TOOLS_KEY_SELECT);
    uint32_t id = g_f.last_req.id;
    amusant_tools_close(&g_t);
    CHECK(g_f.cancels == 2 && g_f.last_cancel == id && !amusant_tools_busy(&g_t));
    uint32_t stale = g_t.stale_dropped;
    reply(AMUSANT_OK, &k_frame);
    CHECK(g_t.stale_dropped == stale + 1 && !g_t.have_preview);
    /* a lost reply is retired by the watchdog and cancels the request */
    open_tools(1);
    to_list();
    g_t.cursor = 1;
    key(AMUSANT_TOOLS_KEY_SELECT);
    g_f.now += AMUSANT_TOOLS_START_MS + AMUSANT_TOOLS_LEARN_MS + AMUSANT_TOOLS_GRACE_MS + 1;
    amusant_tools_tick(&g_t);
    CHECK(g_t.screen == AMUSANT_TOOLS_RESULT && shows("No reply") && g_f.cancels == 1 && !amusant_tools_busy(&g_t));
    /* an ext reply for a send, or a send reply for an ext learn, is not accepted */
    open_tools(1);
    to_list();
    g_t.cursor = 1;
    key(AMUSANT_TOOLS_KEY_SELECT);
    amusant_reply_t r;
    memset(&r, 0, sizeof(r));
    r.request_id = g_f.last_req.id;
    r.kind = AMUSANT_ACT_IR_SEND;
    r.status = AMUSANT_SENT;
    uint32_t stale2 = g_t.stale_dropped;
    amusant_tools_ir_result(&g_t, &r);
    CHECK(g_t.stale_dropped == stale2 + 1 && g_t.screen == AMUSANT_TOOLS_LEARNING);
}

int main(void)
{
    test_ext_row_and_its_request();
    test_ext_results();
    test_ext_cancel_close_and_watchdog();
    printf("amusant_tools_ext_rx_test: %d checks, %d failure(s)\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}

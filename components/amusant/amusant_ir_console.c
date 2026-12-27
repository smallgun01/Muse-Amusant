/*
 * Amusant v2: wired-only IR bench console word (CONFIG_AMUSANT_IR_BENCH).
 * Output lines start with "@amusant.ir"; they carry only fixed-table names,
 * integers and a 16-bit tag, never an address or command. The one exception is the
 * "@amusant.ir.rx" rejected-capture diagnostic: raw RMT levels and microsecond durations
 * (bounded to 12 symbols), printed on the wired console only, for finding why a learn fails.
 */
#include "amusant_ir_bench.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "amusant_board.h"
#include "amusant_diag.h"
#include "amusant_ir_esp.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#if CONFIG_AMUSANT_IR_STORE
#include "amusant_store_esp.h"
#endif
#if CONFIG_AMUSANT_IR_RAW_DUMP
#include "amusant_ir_dump.h"
#endif

#define BENCH_RECORD_ID "bench"
#define BENCH_LEARN_MS AMUSANT_IR_LEARN_TIMEOUT_MAX_MS
#define BENCH_EXPIRY_MS 5000u

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static amusant_nec_frame_t s_frame; /* last frame learned in this boot */
static bool s_have_frame;
static uint32_t s_next_id = 1;
static uint32_t s_learn_id;

#define RX_DIAG_SYMBOLS 12u
static volatile uint16_t s_rx_rejects;                           /* this bench learn */
static volatile uint16_t s_rx_reason[AMUSANT_NEC_RESULT_COUNT_]; /* by reason, this bench learn */

static amusant_status_t bench_resolve(void *ctx, const char *id, amusant_source_t source, amusant_nec_frame_t *out)
{
    (void)ctx;
    if (strcmp(id, BENCH_RECORD_ID) != 0) {
        return AMUSANT_NOT_FOUND;
    }
    if (source != AMUSANT_SRC_BENCH) {
        return AMUSANT_DENIED; /* the bench frame is never offered to another source */
    }
    portENTER_CRITICAL(&s_mux);
    bool have = s_have_frame;
    *out = s_frame;
    portEXIT_CRITICAL(&s_mux);
    return have ? AMUSANT_OK : AMUSANT_NOT_FOUND;
}

void amusant_ir_bench_rx_diag(void *ctx, const uint32_t *words, size_t n, amusant_nec_result_t reason)
{
    (void)ctx;
    if ((unsigned)reason < AMUSANT_NEC_RESULT_COUNT_) {
        s_rx_reason[reason]++;
    }
    s_rx_rejects++;
    int open_lvl;
    int close_lvl;
    amusant_ir_esp_rx_pins(&open_lvl, &close_lvl);
    char buf[352]; /* 12 symbols * 2 * ~8 chars + header: bounded */
    int len = snprintf(buf, sizeof(buf), "@" AMUSANT_IR_WORD ".rx n=%u first=[", (unsigned)n);
    size_t shown = n < RX_DIAG_SYMBOLS ? n : RX_DIAG_SYMBOLS;
    for (size_t i = 0; i < shown && len > 0 && (size_t)len < sizeof(buf) - 40; i++) {
        uint32_t w = words[i];
        len += snprintf(buf + len, sizeof(buf) - (size_t)len, "%s%u:%u,%u:%u", i ? "," : "", (unsigned)((w >> 15) & 1u),
                        (unsigned)(w & 0x7FFFu), (unsigned)((w >> 31) & 1u), (unsigned)((w >> 16) & 0x7FFFu));
    }
    if (len > 0 && (size_t)len < sizeof(buf)) {
        snprintf(buf + len, sizeof(buf) - (size_t)len, "] reason=%s pin_open=%d\n", amusant_nec_result_name(reason),
                 open_lvl);
    }
    fputs(buf, stdout);
    fflush(stdout);
}

/* Appends to a bounded line; once full, further appends are dropped (the line stays NUL-terminated). */
static void put(char *buf, size_t cap, size_t *len, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static void put(char *buf, size_t cap, size_t *len, const char *fmt, ...)
{
    if (*len >= cap - 1) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf + *len, cap - *len, fmt, ap);
    va_end(ap);
    if (n > 0) {
        *len = (size_t)n >= cap - *len ? cap - 1 : *len + (size_t)n;
    }
}

static void put_pmic(char *buf, size_t cap, size_t *len, const char *name, const amusant_board_pmic_snap_t *p)
{
    put(buf, cap, len, " %s=[src:%d,cfg:%d,i2c:%d,mode:%d,out:%d,drv:%d,func0:%d,vin_mv:%d,vout5_mv:%d]", name,
        p->pwr_src, p->pwr_cfg, p->i2c_cfg, p->gpio_mode, p->gpio_out, p->gpio_drv, p->gpio_func0, (int)p->vin_mv,
        (int)p->vout5_mv);
}

#define RX_SUMMARY_MAX 1024u /* one bounded line: counts, levels, pad bits and raw PMIC bytes only */

#if CONFIG_AMUSANT_IR_EXT_RX
/* The external receiver's summary: one short bounded line. The built-in receiver's rail, PMIC and GPIO42 fields do not
 * apply (no EXT_5V is claimed). Counts, reasons and two GPIO10 levels only; never a decoded value. */
static void rx_summary_ext(const struct amusant_ir_learn_result *res)
{
    amusant_ir_esp_rx_info_t in;
    amusant_ir_esp_rx_info(&in);
    int g10_open, g10_close;
    amusant_ir_esp_ext_levels(&g10_open, &g10_close);
    amusant_board_state_t bs;
    amusant_board_state(&bs); /* the board's own EXT_5V counters, read-only, no PMIC access */
    char b[352];
    size_t cap = sizeof(b) - 1, len = 0;
    b[0] = '\0';
    unsigned captures = (unsigned)s_rx_rejects + (res->status == AMUSANT_OK || res->status == AMUSANT_UNSUPPORTED ? 1u : 0u);
    put(b, cap, &len, "@" AMUSANT_IR_WORD ".rx summary source=ext status=%s captures=%u rejects=%u reasons=[",
        amusant_status_name(res->status), captures, (unsigned)s_rx_rejects);
    bool first = true;
    for (int r = 0; r < (int)AMUSANT_NEC_RESULT_COUNT_; r++) {
        if (s_rx_reason[r]) {
            put(b, cap, &len, "%s%s:%u", first ? "" : ",", amusant_nec_result_name((amusant_nec_result_t)r), (unsigned)s_rx_reason[r]);
            first = false;
        }
    }
    /* rail_held: EXT_5V claims the board still holds after the learn (0 expected: an external learn takes none) */
    put(b, cap, &len, "] g10_open=%d g10_close=%d toggles=%u rmt_syms=%u rail_held=%u rail_fault=%d", g10_open, g10_close,
        (unsigned)in.pin_toggles, (unsigned)in.rmt_syms, (unsigned)bs.rail_claims, bs.rail_fault ? 1 : 0);
    b[len] = '\n';
    b[len + 1] = '\0';
    fputs(b, stdout);
    fflush(stdout);
    memset((void *)s_rx_reason, 0, sizeof(s_rx_reason));
    s_rx_rejects = 0;
}
#endif

void amusant_ir_bench_rx_summary(void *ctx, const struct amusant_ir_learn_result *res)
{
    (void)ctx;
#if CONFIG_AMUSANT_IR_EXT_RX
    if (res->ext) {
        rx_summary_ext(res);
        return;
    }
#endif
    amusant_ir_esp_rx_info_t in;
    amusant_ir_esp_rx_info(&in);
    /* PSRAM: the worker's stack is small and the internal heap is the scarce one */
    char *buf = heap_caps_malloc(RX_SUMMARY_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    char small[96];
    size_t cap = buf ? RX_SUMMARY_MAX : sizeof(small), len = 0;
    char *b = buf ? buf : small;
    b[0] = '\0';
    cap -= 1; /* room for the newline */
    amusant_status_t status = res->status;
    unsigned captures = (unsigned)s_rx_rejects + (status == AMUSANT_OK ? 1u : 0u);
#if CONFIG_AMUSANT_IR_EXT_RX
    put(b, cap, &len, "@" AMUSANT_IR_WORD ".rx summary source=builtin status=%s captures=%u rejects=%u reasons=[",
#else
    put(b, cap, &len, "@" AMUSANT_IR_WORD ".rx summary status=%s captures=%u rejects=%u reasons=[",
#endif
        amusant_status_name(status), captures, (unsigned)s_rx_rejects);
    bool first = true;
    for (int r = 0; r < (int)AMUSANT_NEC_RESULT_COUNT_; r++) {
        if (s_rx_reason[r]) {
            put(b, cap, &len, "%s%s:%u", first ? "" : ",", amusant_nec_result_name((amusant_nec_result_t)r),
                (unsigned)s_rx_reason[r]);
            first = false;
        }
    }
    put(b, cap, &len, "] pin_pre=%d pin_ms=[", in.pin_pre);
    static const uint16_t ms[AMUSANT_IR_PIN_SAMPLES] = {1, 10, 50, 100, 200, 500};
    for (unsigned i = 0; i < AMUSANT_IR_PIN_SAMPLES; i++) {
        put(b, cap, &len, "%s%u:%d", i ? "," : "", (unsigned)ms[i], in.pin_ms[i]);
    }
    /* ext5v: PWR_CFG bit 3 read back during the learn (1 = rail on); src bit 1 = a source on 5VINOUT */
    put(b, cap, &len,
        "] pin_open=%d pin_close=%d toggles=%u rmt_syms=%u settle_ms=%u settle_discards=%u settle_syms=%u "
        "settle_edges=%u pull_up=%d pad_pre=[pu:%d,pd:%d,ie:%d,fun:%d] pad_rx=[pu:%d,pd:%d,ie:%d,fun:%d] "
        "ext5v_open=%d ext5v_close=%d cfg06_open=%d cfg06_close=%d pwr_src_pre=%d pwr_src_open=%d",
        in.pin_open, in.pin_close, (unsigned)in.pin_toggles, (unsigned)in.rmt_syms, (unsigned)in.settle_ms,
        (unsigned)in.settle_discards, (unsigned)in.settle_syms, (unsigned)in.settle_edges, in.pull_up ? 1 : 0,
        in.pad_pre.pu, in.pad_pre.pd, in.pad_pre.ie, in.pad_pre.fun, in.pad_rx.pu, in.pad_rx.pd, in.pad_rx.ie,
        in.pad_rx.fun, in.cfg_open < 0 ? -1 : (in.cfg_open >> 3) & 1, in.cfg_close < 0 ? -1 : (in.cfg_close >> 3) & 1,
        in.cfg_open, in.cfg_close, in.pwr_src_pre, in.src_open);
    put_pmic(b, cap, &len, "pmic_pre", &in.pmic_pre);
    put_pmic(b, cap, &len, "pmic_open", &in.pmic_open);
    put_pmic(b, cap, &len, "pmic_close", &in.pmic_close);
    b[len] = '\n';
    b[len + 1] = '\0';
    fputs(b, stdout); /* one call: the line is not interleaved with other output */
    fflush(stdout);
    heap_caps_free(buf);
    /* this learn's reject counts are reported: the next learn starts from zero, whatever its source */
    memset((void *)s_rx_reason, 0, sizeof(s_rx_reason));
    s_rx_rejects = 0;
}

#if CONFIG_AMUSANT_IR_EXT_TX
/* One bounded wired line per measured send, from any source, printed after the rail release call (amusant_ir_esp.c). Counts,
 * millivolts and microseconds only; never part of a Muse reply. */
void amusant_ir_bench_tx_report(const amusant_tx_report_t *rep)
{
    char b[208];
    int n = amusant_tx_report_format(rep, b, sizeof(b) - 1);
    if (n < 0) {
        return;
    }
    printf("@" AMUSANT_IR_WORD ".tx sample %s\n", b);
    fflush(stdout);
}
#endif

#if AMUSANT_IR_SENDCAP
/* The send-and-capture result, printed after everything was released (design 8.10). Two bounded lines: the verdict with the first
 * mismatch and the timing summary, then the first pairs of the capture. A NEC address or command is never printed, only the
 * 16-bit tags of the frame sent and the frame decoded. */
static void sendcap_reply(const amusant_reply_t *r)
{
    if (r->status != AMUSANT_SENT) {
        printf("@" AMUSANT_IR_WORD " sendcap %s appliance=unknown\n", amusant_status_name(r->status));
        return;
    }
    char *buf = heap_caps_malloc(512, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); /* the worker's stack is small */
    char small[96];
    char *b = buf ? buf : small;
    unsigned cap = buf ? 512u : (unsigned)sizeof(small);
    amusant_sendcap_format(&r->sendcap, b, cap);
    printf("@" AMUSANT_IR_WORD " sendcap sent appliance=unknown %s %s\n", r->sendcap.pass ? "PASS" : "FAIL", b);
    amusant_sendcap_format_raw(&r->sendcap, b, cap);
    printf("@" AMUSANT_IR_WORD " sendcap raw %s\n", b);
    heap_caps_free(buf);
}
#endif

#if CONFIG_AMUSANT_IR_RAW_DUMP
/* The end of a raw dump, printed after everything was released. A refused or failed start prints its status; the end
 * line follows for a session that ended or was cut short (reason from the status when the service never set it). */
static void dump_reply(const amusant_reply_t *r)
{
    amusant_ir_dump_reason_t reason = r->dump_reason;
    bool end = true;
    if (r->status != AMUSANT_OK) {
        printf("@" AMUSANT_IR_WORD " dump %s\n", amusant_status_name(r->status));
        end = r->status == AMUSANT_CANCELLED || r->status == AMUSANT_PREEMPTED || r->status == AMUSANT_IO_ERROR;
        reason = r->status == AMUSANT_CANCELLED   ? AMUSANT_IR_DUMP_END_CANCELLED
                 : r->status == AMUSANT_PREEMPTED ? AMUSANT_IR_DUMP_END_PREEMPTED
                                                  : AMUSANT_IR_DUMP_END_IO_ERROR;
    }
    char line[96];
    if (end && amusant_ir_dump_format_end(line, sizeof(line), r->dump_captures, r->dump_dropped, reason) > 0) {
        fputs(line, stdout);
    }
}
#endif

static void on_reply(void *ctx, const amusant_reply_t *r)
{
    (void)ctx;
#if AMUSANT_IR_SENDCAP
    if (r->kind == AMUSANT_ACT_IR_SENDCAP) {
        sendcap_reply(r);
        fflush(stdout);
        return;
    }
#endif
#if CONFIG_AMUSANT_IR_RAW_DUMP
    if (r->kind == AMUSANT_ACT_IR_DUMP
#if AMUSANT_IR_EXT_DUMP
        || r->kind == AMUSANT_ACT_IR_DUMP_EXT
#endif
    ) {
        dump_reply(r);
        fflush(stdout);
        return;
    }
#endif
#if CONFIG_AMUSANT_IR_EXT_RX
    const bool ext = r->kind == AMUSANT_ACT_IR_LEARN_EXT;
#define EXT_TAG (ext ? " source=ext" : "")
#else
#define EXT_TAG ""
#endif
    if (r->kind == AMUSANT_ACT_IR_LEARN
#if CONFIG_AMUSANT_IR_EXT_RX
        || ext
#endif
    ) {
        /* the per-learn summary comes from the IR service (amusant_ir_bench_rx_summary), for every source */
        if (r->status == AMUSANT_OK) {
#if CONFIG_AMUSANT_IR_LEARN_LONG
            if (r->have_long) {
                printf("@" AMUSANT_IR_WORD " learn ok kind=long proto=%u len=%u rejected=%u%s (RAM only; not saved)\n",
                       (unsigned)r->long_frame.proto, (unsigned)r->long_frame.len, (unsigned)r->rejected, EXT_TAG);
                fflush(stdout);
                return;
            }
#endif
            portENTER_CRITICAL(&s_mux);
            s_frame = r->frame;
            s_have_frame = true;
            portEXIT_CRITICAL(&s_mux);
#if CONFIG_AMUSANT_IR_EXT_RX
            printf("@" AMUSANT_IR_WORD " learn ok tag=%04x variant=%s rejected=%u%s (RAM only; not saved)\n",
                   amusant_nec_fingerprint(&r->frame),
                   r->frame.variant == AMUSANT_NEC_EXTENDED ? "extended" : "standard", (unsigned)r->rejected, EXT_TAG);
        } else {
            printf("@" AMUSANT_IR_WORD " learn %s rejected=%u last=%s%s\n", amusant_status_name(r->status),
                   (unsigned)r->rejected, amusant_nec_result_name(r->last_reject), EXT_TAG);
#else
            printf("@" AMUSANT_IR_WORD " learn ok tag=%04x variant=%s rejected=%u (RAM only; not saved)\n",
                   amusant_nec_fingerprint(&r->frame),
                   r->frame.variant == AMUSANT_NEC_EXTENDED ? "extended" : "standard", (unsigned)r->rejected);
        } else {
            printf("@" AMUSANT_IR_WORD " learn %s rejected=%u last=%s\n", amusant_status_name(r->status),
                   (unsigned)r->rejected, amusant_nec_result_name(r->last_reject));
#endif
        }
    } else {
        printf("@" AMUSANT_IR_WORD " send %s appliance=unknown\n", amusant_status_name(r->status));
    }
    fflush(stdout);
}

static void print_status(void)
{
    amusant_ir_esp_status_t s;
    amusant_ir_esp_status(&s);
    amusant_board_state_t b;
    amusant_board_state(&b);
    printf("@" AMUSANT_IR_WORD " {\"init\":%s,\"worker\":%s,\"state\":\"%s\",\"leases\":%u,\"queued\":%u,"
           "\"rail_allowed\":%s,\"rail_claims\":%u,\"rail_fault\":%s,\"amp_excluded\":%s,\"amp_preempts\":%u,"
           "\"learn_ok\":%u,\"learn_failed\":%u,\"sent\":%u,\"send_failed\":%u,\"rejected_captures\":%u,"
           "\"accepted\":%u,\"rejected\":%u,\"rate_limited\":%u,\"have_frame\":%s,\"last_reject\":\"%s\"}\n",
           s.initialized ? "true" : "false", s.worker_running ? "true" : "false", amusant_ir_state_name(s.state),
           (unsigned)s.leases, (unsigned)s.queued, s.policy.rail_allowed ? "true" : "false", (unsigned)b.rail_claims,
           b.rail_fault ? "true" : "false", b.amp_excluded ? "true" : "false", (unsigned)b.amp_preempts,
           (unsigned)s.ir.learn_ok, (unsigned)s.ir.learn_failed, (unsigned)s.ir.sent, (unsigned)s.ir.send_failed,
           (unsigned)s.ir.rejected_captures, (unsigned)s.broker.accepted, (unsigned)s.broker.rejected,
           (unsigned)s.broker.rate_limited, s_have_frame ? "true" : "false", amusant_nec_result_name(s.ir.last_reject));
#if CONFIG_AMUSANT_IR_EXT_TX
    {
        amusant_tx_report_t t;
        char tb[208];
        amusant_ir_esp_tx_last(&t); /* the last measured send of this boot; "samples=none" before the first */
        amusant_tx_report_format(&t, tb, sizeof(tb) - 1);
        printf("@" AMUSANT_IR_WORD ".tx last %s\n", tb);
    }
#endif
#if CONFIG_AMUSANT_IR_STORE
    /* The store's counters only: no label, address or command. */
    amusant_store_esp_status_t ss;
    amusant_store_esp_status(&ss);
    printf("@" AMUSANT_IR_WORD " {\"store\":\"%s\",\"records\":%u,\"unusable\":%u,\"gen\":%u,\"commits\":%u,\"commit_failed\":%u,"
           "\"budget_refused\":%u,\"denied\":%u,\"slot_invalid\":%u,\"wipes\":%u,\"wipe_failed\":%u}\n",
           amusant_store_state_name(ss.state), (unsigned)ss.count, (unsigned)ss.stats.records_unusable, (unsigned)ss.generation, (unsigned)ss.stats.commits,
           (unsigned)ss.stats.commit_failed, (unsigned)ss.stats.budget_refused, (unsigned)ss.stats.denied,
           (unsigned)ss.stats.slot_invalid, (unsigned)ss.stats.wipes, (unsigned)ss.stats.wipe_failed);
#endif
}

static void submit(amusant_action_t kind)
{
    amusant_ir_esp_set_records((amusant_record_port_t){bench_resolve, NULL});
    amusant_request_t req;
    memset(&req, 0, sizeof(req));
    req.id = s_next_id++;
    req.source = AMUSANT_SRC_BENCH;
    req.kind = kind;
    req.expires_ms = amusant_ir_esp_now_ms() + BENCH_EXPIRY_MS;
    req.done = on_reply;
    if (kind == AMUSANT_ACT_IR_LEARN
#if CONFIG_AMUSANT_IR_EXT_RX
        || kind == AMUSANT_ACT_IR_LEARN_EXT
#endif
    ) {
        memset((void *)s_rx_reason, 0, sizeof(s_rx_reason));
        s_rx_rejects = 0;
        req.arg.learn.timeout_ms = BENCH_LEARN_MS;
    } else {
        strcpy(req.arg.send.record_id, BENCH_RECORD_ID);
        req.arg.send.repeats = 0;
    }
    amusant_status_t st = amusant_ir_esp_submit(&req);
    if (st == AMUSANT_PENDING) {
#if CONFIG_AMUSANT_IR_EXT_RX
        if (kind == AMUSANT_ACT_IR_LEARN_EXT) {
            s_learn_id = req.id;
            printf("@" AMUSANT_IR_WORD " learn ext pending (remote 30 cm or more from the receiver, press once; >" AMUSANT_IR_WORD " cancel)\n");
        } else
#endif
        if (kind == AMUSANT_ACT_IR_LEARN) {
            s_learn_id = req.id;
            printf("@" AMUSANT_IR_WORD " learn pending (point the remote, press once; >" AMUSANT_IR_WORD " cancel)\n");
        } else {
            printf("@" AMUSANT_IR_WORD " send pending\n");
        }
    } else {
#if CONFIG_AMUSANT_IR_EXT_RX
        const char *what = kind == AMUSANT_ACT_IR_LEARN_EXT ? "learn ext" : kind == AMUSANT_ACT_IR_LEARN ? "learn" : "send";
#else
        const char *what = kind == AMUSANT_ACT_IR_LEARN ? "learn" : "send";
#endif
        printf("@" AMUSANT_IR_WORD " %s %s\n", what, amusant_status_name(st));
    }
}

#if CONFIG_AMUSANT_IR_RAW_DUMP
/* ">amusant.ir dump [ext] <seconds>": 5..60, digits only. The service itself re-checks the range. */
static void submit_dump(const char *arg, bool ext)
{
    unsigned secs = 0;
    size_t digits = 0;
    for (; arg[digits] >= '0' && arg[digits] <= '9' && digits < 3; digits++) {
        secs = secs * 10u + (unsigned)(arg[digits] - '0');
    }
#if AMUSANT_IR_EXT_DUMP
    if (digits == 0 || arg[digits] != '\0' || secs * 1000u < AMUSANT_IR_DUMP_MIN_MS || secs * 1000u > AMUSANT_IR_DUMP_MAX_MS) {
        printf("@" AMUSANT_IR_WORD " error usage: %s <5..60>\n", ext ? "dump ext" : "dump");
        return;
    }
#else
    (void)ext;
    if (digits == 0 || arg[digits] != '\0' || secs * 1000u < AMUSANT_IR_DUMP_MIN_MS || secs * 1000u > AMUSANT_IR_DUMP_MAX_MS) {
        printf("@" AMUSANT_IR_WORD " error usage: dump <5..60>\n");
        return;
    }
#endif
    amusant_request_t req;
    memset(&req, 0, sizeof(req));
    req.id = s_next_id++;
    req.source = AMUSANT_SRC_BENCH;
#if AMUSANT_IR_EXT_DUMP
    req.kind = ext ? AMUSANT_ACT_IR_DUMP_EXT : AMUSANT_ACT_IR_DUMP;
#else
    (void)ext;
    req.kind = AMUSANT_ACT_IR_DUMP;
#endif
    req.expires_ms = amusant_ir_esp_now_ms() + BENCH_EXPIRY_MS;
    req.done = on_reply;
    req.arg.learn.timeout_ms = secs * 1000u;
    amusant_status_t st = amusant_ir_esp_submit(&req);
#if AMUSANT_IR_EXT_DUMP
    if (st == AMUSANT_PENDING) {
        s_learn_id = req.id; /* ">amusant.ir cancel" ends the dump */
        printf("@" AMUSANT_IR_WORD " %s pending seconds=%u (%s; >" AMUSANT_IR_WORD " cancel)\n",
               ext ? "dump ext" : "dump", secs,
               ext ? "remote 30 cm or more from ext receiver, press keys" : "point the remote, press keys");
    } else {
        printf("@" AMUSANT_IR_WORD " %s %s\n", ext ? "dump ext" : "dump", amusant_status_name(st));
    }
#else
    if (st == AMUSANT_PENDING) {
        s_learn_id = req.id; /* ">amusant.ir cancel" ends the dump */
        printf("@" AMUSANT_IR_WORD " dump pending seconds=%u (point the remote, press keys; >" AMUSANT_IR_WORD " cancel)\n", secs);
    } else {
        printf("@" AMUSANT_IR_WORD " dump %s\n", amusant_status_name(st));
    }
#endif
}
#endif

#if AMUSANT_IR_SENDCAP
/* ">amusant.ir sendcap <id> [nosample]": the record id of a stored record ("ir<N>") or "bench". The id is checked here
 * for shape and again by the broker; the source is always the bench, and the broker admits this action for no other source. */
static void submit_sendcap(const char *arg)
{
    char id[AMUSANT_RECORD_ID_MAX + 1];
    size_t n = 0;
    while (arg[n] && arg[n] != ' ' && n < AMUSANT_RECORD_ID_MAX) {
        id[n] = arg[n];
        n++;
    }
    id[n] = '\0';
    const char *rest = arg + n;
    bool no_sample = false;
    if (*rest == ' ' && !strcmp(rest + 1, "nosample")) {
        no_sample = true;
        rest += 1 + sizeof("nosample") - 1;
    }
    if (n == 0 || *rest != '\0' || !amusant_record_id_valid(id)) {
        printf("@" AMUSANT_IR_WORD " error usage: sendcap <record id> [nosample]\n");
        return;
    }
    /* s_records is an additive 3-slot table (bench, preview, store): registering bench_resolve never overwrites the store. */
    if (!amusant_ir_esp_set_records((amusant_record_port_t){bench_resolve, NULL})) {
        printf("@" AMUSANT_IR_WORD " sendcap unavailable (record table full)\n");
        return;
    }
#if CONFIG_AMUSANT_IR_STORE
    if (strcmp(id, BENCH_RECORD_ID) != 0) {
        /* register_resolver() in amusant_store_esp.c runs lazily on the first store job. On a cold boot before Menu or
         * Muse opened the store, kick off an async load so the next sendcap sees stored records without blocking here. */
        amusant_store_esp_status_t ss;
        amusant_store_esp_status(&ss);
        if (ss.state == AMUSANT_STORE_UNLOADED) {
            static const amusant_store_job_t k_load = {.kind = AMUSANT_STORE_JOB_LOAD};
            amusant_status_t lst = amusant_store_esp_submit(&k_load, NULL, NULL);
            printf("@" AMUSANT_IR_WORD " sendcap %s (loading store; retry)\n", amusant_status_name(lst));
            return;
        }
    }
#endif
    amusant_request_t req;
    memset(&req, 0, sizeof(req));
    req.id = s_next_id++;
    req.source = AMUSANT_SRC_BENCH;
    req.kind = AMUSANT_ACT_IR_SENDCAP;
    req.expires_ms = amusant_ir_esp_now_ms() + BENCH_EXPIRY_MS;
    req.done = on_reply;
    strcpy(req.arg.send.record_id, id);
    req.arg.send.repeats = 0;
    req.arg.send.no_sample = no_sample;
    amusant_status_t st = amusant_ir_esp_submit(&req);
    if (st == AMUSANT_PENDING) {
        printf("@" AMUSANT_IR_WORD " sendcap pending (external receiver 30 cm or more in front of the emitter under test%s)\n",
               no_sample ? ", sampler off" : "");
    } else {
        printf("@" AMUSANT_IR_WORD " sendcap %s\n", amusant_status_name(st));
    }
}
#endif

#if CONFIG_AMUSANT_IR_LEARN_LONG
/* ">amusant.ir long <id>" (req 4.19): wired-only readback of a stored learned long frame for C1-C5 comparison.
 * Never exposed on BLE, Link, or Muse ir.list. */
static void print_long(const char *arg)
{
    if (!arg || !arg[0] || !amusant_record_id_valid(arg)) {
        printf("@" AMUSANT_IR_WORD " error usage: long <record id>\n");
        return;
    }
    amusant_store_esp_status_t ss;
    amusant_store_esp_status(&ss);
    if (ss.state == AMUSANT_STORE_UNLOADED) {
        static const amusant_store_job_t k_load = {.kind = AMUSANT_STORE_JOB_LOAD};
        amusant_status_t lst = amusant_store_esp_submit(&k_load, NULL, NULL);
        printf("@" AMUSANT_IR_WORD " long %s (loading store; retry)\n", amusant_status_name(lst));
        return;
    }
    amusant_learnlong_frame_t lf;
    amusant_status_t st = amusant_store_esp_read_long(arg, AMUSANT_SRC_BENCH, &lf);
    if (st != AMUSANT_OK) {
        printf("@" AMUSANT_IR_WORD " long %s %s\n", arg, amusant_status_name(st));
        return;
    }
    char hex[192];
    if (amusant_learnlong_format_hex(&lf, hex, sizeof(hex)) < 0) {
        printf("@" AMUSANT_IR_WORD " long %s invalid\n", arg);
        return;
    }
    printf("@" AMUSANT_IR_WORD " long %s %s\n", arg, hex);
}
#endif

bool amusant_ir_bench_console(const char *line, bool not_wireless)
{
    const size_t wl = sizeof(AMUSANT_IR_WORD) - 1;
    if (!line || strncmp(line, AMUSANT_IR_WORD, wl) != 0 || (line[wl] != '\0' && line[wl] != ' ')) {
        return false;
    }
    if (!amusant_diag_wired_source(not_wireless, pcTaskGetName(NULL))) {
        printf("@" AMUSANT_IR_WORD " error wired-only\n");
        fflush(stdout);
        return true;
    }
    const char *arg = line[wl] ? line + wl + 1 : "status";
    if (!strcmp(arg, "status")) {
        print_status();
    } else if (!strcmp(arg, "learn")) {
        submit(AMUSANT_ACT_IR_LEARN);
#if CONFIG_AMUSANT_IR_EXT_RX
    } else if (!strcmp(arg, "learn ext")) {
        submit(AMUSANT_ACT_IR_LEARN_EXT); /* the external receiver on GPIO10; same wired-only check as every argument */
#endif
    } else if (!strcmp(arg, "send")) {
        submit(AMUSANT_ACT_IR_SEND);
#if AMUSANT_IR_SENDCAP
    } else if (!strncmp(arg, "sendcap", 7) && (arg[7] == '\0' || arg[7] == ' ')) {
        submit_sendcap(arg[7] ? arg + 8 : arg + 7); /* both Grove gates; same wired-only check as every argument */
#endif
#if AMUSANT_IR_EXT_DUMP
    } else if (!strncmp(arg, "dump ext", 8) && (arg[8] == '\0' || arg[8] == ' ')) {
        submit_dump(arg[8] ? arg + 9 : arg + 8, true); /* capture-only G10 dump (task 24 go/no-go), wired only */
#endif
#if CONFIG_AMUSANT_IR_LEARN_LONG
    } else if (!strncmp(arg, "long", 4) && (arg[4] == '\0' || arg[4] == ' ')) {
        print_long(arg[4] ? arg + 5 : arg + 4); /* wired-only readback (req 4.19) */
#endif
#if CONFIG_AMUSANT_IR_RAW_DUMP
    } else if (!strncmp(arg, "dump", 4) && (arg[4] == '\0' || arg[4] == ' ')) {
        submit_dump(arg[4] ? arg + 5 : arg + 4, false);
#endif
    } else if (!strcmp(arg, "cancel")) {
        printf("@" AMUSANT_IR_WORD " cancel %s\n", amusant_status_name(amusant_ir_esp_cancel(s_learn_id)));
    } else {
#if AMUSANT_IR_SENDCAP && AMUSANT_IR_EXT_DUMP
        printf("@" AMUSANT_IR_WORD " error usage: status|learn|learn ext|cancel|send|sendcap <id> [nosample]|dump <5..60>|dump ext <5..60>\n");
#elif AMUSANT_IR_EXT_DUMP
        printf("@" AMUSANT_IR_WORD " error usage: status|learn|learn ext|cancel|send|dump <5..60>|dump ext <5..60>\n");
#elif AMUSANT_IR_SENDCAP
        printf("@" AMUSANT_IR_WORD " error usage: status|learn|learn ext|cancel|send|sendcap <id> [nosample]\n");
#elif CONFIG_AMUSANT_IR_EXT_RX
        printf("@" AMUSANT_IR_WORD " error usage: status|learn|learn ext|cancel|send\n");
#else
        printf("@" AMUSANT_IR_WORD " error usage: status|learn|cancel|send\n");
#endif
    }
    fflush(stdout);
    return true;
}

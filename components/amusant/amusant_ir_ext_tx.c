/*
 * Amusant v2: GPIO9 ownership and the send-time vout5 sampler of the external IR emitters (host-testable, no ESP-IDF).
 * Compiled only with CONFIG_AMUSANT_IR_EXT_TX (components/amusant/CMakeLists.txt).
 */
#include "amusant_ir_ext_tx.h"

#include <stdio.h>
#include <string.h>

/* ------------------------------------------------------------ sampler (pure) */

void amusant_tx_sampler_begin(amusant_tx_sampler_t *s, int64_t rail_on_us)
{
    memset(s, 0, sizeof(*s));
    s->begun = true;
    s->on_us = rail_on_us;
    s->last_us = rail_on_us;
    s->vmin_mv = -1;
    s->vfirst_mv = -1;
    s->vmax_mv = -1;
    s->vlast_mv = -1;
}

static void sampler_gap(amusant_tx_sampler_t *s, int64_t t_us, amusant_tx_gap_where_t where)
{
    int64_t g = t_us - s->last_us;
    uint32_t gap = g < 0 ? 0u : g > (int64_t)UINT32_MAX ? UINT32_MAX : (uint32_t)g;
    if (s->gap_where == AMUSANT_TX_GAP_NONE || gap > s->gap_max_us) { /* the first of equal gaps keeps the label */
        s->gap_max_us = gap;
        s->gap_where = where;
    }
}

void amusant_tx_sampler_add(amusant_tx_sampler_t *s, int64_t t_us, int32_t mv)
{
    if (!s->begun || s->ended) {
        return;
    }
    sampler_gap(s, t_us, s->samples ? AMUSANT_TX_GAP_BETWEEN : AMUSANT_TX_GAP_ON_FIRST);
    s->last_us = t_us;
    if (s->samples == 0) {
        s->vfirst_mv = mv;
        s->vmin_mv = mv;
        s->vmax_mv = mv;
    } else {
        if (mv < s->vmin_mv) {
            s->vmin_mv = mv;
        }
        if (mv > s->vmax_mv) {
            s->vmax_mv = mv;
        }
    }
    s->vlast_mv = mv;
    s->samples++;
}

void amusant_tx_sampler_end(amusant_tx_sampler_t *s, int64_t off_us)
{
    if (!s->begun || s->ended) {
        return;
    }
    sampler_gap(s, off_us, AMUSANT_TX_GAP_LAST_OFF);
    s->ended = true;
}

void amusant_tx_sampler_report(const amusant_tx_sampler_t *s, bool sampling, amusant_tx_report_t *out)
{
    memset(out, 0, sizeof(*out));
    out->valid = true;
    out->sampling = sampling;
    out->vout5_min_mv = -1;
    out->vout5_first_mv = -1;
    out->vout5_max_mv = -1;
    out->vout5_last_mv = -1;
    if (!sampling) {
        return; /* the bench turned the sampler off: no numbers, and no pass */
    }
    out->samples = s->samples;
    out->failed_reads = s->failed_reads;
    out->vout5_min_mv = s->samples ? s->vmin_mv : -1;
    out->vout5_first_mv = s->samples ? s->vfirst_mv : -1;
    out->vout5_max_mv = s->samples ? s->vmax_mv : -1;
    out->vout5_last_mv = s->samples ? s->vlast_mv : -1;
    out->gap_max_us = s->gap_max_us;
    out->gap_where = s->gap_where;
    if (s->samples == 0) {
        out->fail |= AMUSANT_TX_FAIL_COUNT;
    }
    if (s->gap_max_us > AMUSANT_TX_SAMPLE_GAP_MAX_US) {
        out->fail |= AMUSANT_TX_FAIL_GAP;
    }
    if (s->samples && s->vmin_mv < AMUSANT_TX_SAMPLE_VMIN_MV) {
        out->fail |= AMUSANT_TX_FAIL_VMIN;
    }
    out->pass = out->fail == 0;
}

const char *amusant_tx_gap_where_name(amusant_tx_gap_where_t w)
{
    switch (w) {
    case AMUSANT_TX_GAP_ON_FIRST: return "on_first";
    case AMUSANT_TX_GAP_BETWEEN: return "between";
    case AMUSANT_TX_GAP_LAST_OFF: return "last_off";
    case AMUSANT_TX_GAP_NONE: break;
    }
    return "none";
}

int amusant_tx_report_format(const amusant_tx_report_t *r, char *buf, unsigned cap)
{
    if (!buf || cap == 0) {
        return 0;
    }
    if (!r || !r->valid) {
        return snprintf(buf, cap, "samples=none");
    }
    if (!r->sampling) {
        return snprintf(buf, cap, "sampling=off result=NOT MEASURED");
    }
    char why[32];
    why[0] = '\0';
    if (!r->pass) {
        size_t n = 0;
        static const struct {
            uint8_t bit;
            const char *name;
        } k_why[] = {{AMUSANT_TX_FAIL_COUNT, "count"}, {AMUSANT_TX_FAIL_GAP, "gap"}, {AMUSANT_TX_FAIL_VMIN, "vmin"}};
        for (size_t i = 0; i < sizeof(k_why) / sizeof(k_why[0]); i++) {
            if (r->fail & k_why[i].bit) {
                n += (size_t)snprintf(why + n, sizeof(why) - n, "%s%s", n ? "," : ":", k_why[i].name);
            }
        }
    }
    return snprintf(buf, cap,
                    "samples=%u vout5_min_mv=%d first=%d max=%d last=%d gap_max_us=%u where=%s failed_reads=%u result=%s%s",
                    (unsigned)r->samples, (int)r->vout5_min_mv, (int)r->vout5_first_mv, (int)r->vout5_max_mv,
                    (int)r->vout5_last_mv, (unsigned)r->gap_max_us, amusant_tx_gap_where_name(r->gap_where),
                    (unsigned)r->failed_reads, r->pass ? "PASS" : "FAIL", why);
}

/* ------------------------------------------------------------ pin layer */

void amusant_ir_ext_tx_init(amusant_ir_ext_tx_t *x)
{
    memset(x, 0, sizeof(*x));
    x->sampling = true;
}

static bool port_ok(const amusant_ir_ext_tx_port_t *p)
{
    return p && p->pin_low && p->tx_signal && p->pin_connect && p->read_vout5 && p->now_us && p->wait_slice && p->delay_us;
}

amusant_status_t amusant_ir_ext_tx_boot(amusant_ir_ext_tx_t *x, const amusant_ir_ext_tx_port_t *port)
{
    if (!x || !port_ok(port)) {
        return AMUSANT_INVALID;
    }
    if (port->pin_low(port->ctx, AMUSANT_IR_EXT_TX_GPIO) != AMUSANT_OK) {
        x->failed = true; /* every send fails closed before any transmission (no half send on the built-in LED alone) */
        return AMUSANT_IO_ERROR;
    }
    return AMUSANT_OK;
}

/* One sample: the read waits at most AMUSANT_TX_SAMPLE_LOCK_MS for the board lock; the timestamp is taken when it returns.
 * A failed read or a lock timeout adds no sample (the gap grows) and never changes the send's result. */
static void take_sample(amusant_ir_ext_tx_t *x, const amusant_ir_ext_tx_port_t *port)
{
    if (!x->sampling || !x->smp.begun || x->smp.ended) {
        return;
    }
    int32_t mv = -1;
    amusant_status_t st = port->read_vout5(port->ctx, AMUSANT_TX_SAMPLE_LOCK_MS, &mv);
    int64_t t = port->now_us(port->ctx);
    if (st != AMUSANT_OK || mv < 0) {
        x->smp.failed_reads++;
        return;
    }
    amusant_tx_sampler_add(&x->smp, t, mv);
}

void amusant_ir_ext_tx_claimed(amusant_ir_ext_tx_t *x, const amusant_ir_ext_tx_port_t *port, int64_t rail_on_us)
{
    if (!x || !port_ok(port)) {
        return;
    }
    x->connected = false;
    x->send_active = false;
    x->report_ready = false;
    if (port->pin_low(port->ctx, AMUSANT_IR_EXT_TX_GPIO) != AMUSANT_OK) {
        x->failed = true;
    }
    memset(&x->smp, 0, sizeof(x->smp));
    if (x->sampling) {
        amusant_tx_sampler_begin(&x->smp, rail_on_us);
        take_sample(x, port); /* right after the claim */
    }
}

amusant_status_t amusant_ir_ext_tx_open(amusant_ir_ext_tx_t *x, const amusant_ir_ext_tx_port_t *port)
{
    if (!x || !port_ok(port)) {
        return AMUSANT_INVALID;
    }
    x->send_active = true;
    if (x->failed) {
        return AMUSANT_IO_ERROR;
    }
    int sig = -1;
    if (port->tx_signal(port->ctx, &sig) != AMUSANT_OK || sig < AMUSANT_EXT_TX_SIG_MIN || sig > AMUSANT_EXT_TX_SIG_MAX) {
        return AMUSANT_IO_ERROR; /* not an RMT TX signal: nothing is connected and nothing will be transmitted */
    }
    x->connected = true; /* set before the call: a connect that fails half way is still undone by close */
    if (port->pin_connect(port->ctx, AMUSANT_IR_EXT_TX_GPIO, sig) != AMUSANT_OK) {
        return AMUSANT_IO_ERROR;
    }
    return AMUSANT_OK;
}

void amusant_ir_ext_tx_settle(amusant_ir_ext_tx_t *x, const amusant_ir_ext_tx_port_t *port, int64_t until_us)
{
    if (!x || !port_ok(port)) {
        return;
    }
    for (;;) {
        int64_t left = until_us - port->now_us(port->ctx);
        if (left <= 0) {
            return;
        }
        const int64_t slice = (int64_t)AMUSANT_TX_SAMPLE_PERIOD_MS * 1000;
        port->delay_us(port->ctx, (uint32_t)(left < slice ? left : slice));
        take_sample(x, port);
    }
}

amusant_status_t amusant_ir_ext_tx_wait_done(amusant_ir_ext_tx_t *x, const amusant_ir_ext_tx_port_t *port, uint32_t timeout_ms)
{
    if (!x || !port_ok(port)) {
        return AMUSANT_INVALID;
    }
    const int64_t deadline = port->now_us(port->ctx) + (int64_t)timeout_ms * 1000;
    for (;;) {
        int64_t left_us = deadline - port->now_us(port->ctx);
        uint32_t slice = AMUSANT_TX_SAMPLE_PERIOD_MS;
        if (left_us < (int64_t)slice * 1000) {
            slice = left_us <= 0 ? 1u : (uint32_t)((left_us + 999) / 1000);
        }
        amusant_status_t st = port->wait_slice(port->ctx, slice);
        take_sample(x, port); /* after every slice, the last one after the transmission is done */
        if (st == AMUSANT_OK) {
            return AMUSANT_OK;
        }
        if (st != AMUSANT_TIMEOUT) {
            return st;
        }
        if (port->now_us(port->ctx) >= deadline) {
            return AMUSANT_TIMEOUT;
        }
    }
}

void amusant_ir_ext_tx_close(amusant_ir_ext_tx_t *x, const amusant_ir_ext_tx_port_t *port)
{
    if (!x || !port_ok(port) || !x->connected) {
        return;
    }
    x->connected = false;
    if (port->pin_low(port->ctx, AMUSANT_IR_EXT_TX_GPIO) != AMUSANT_OK) {
        x->failed = true; /* the pin could not be driven low: no further send until a reboot re-drives it */
    }
}

void amusant_ir_ext_tx_release_begin(amusant_ir_ext_tx_t *x, const amusant_ir_ext_tx_port_t *port)
{
    if (!x || !port_ok(port)) {
        return;
    }
    if (!x->send_active || x->report_ready) {
        return; /* a learn, or the retry of a release whose first call already made the report */
    }
    if (!x->smp.begun && x->sampling) {
        return;
    }
    amusant_tx_sampler_end(&x->smp, port->now_us(port->ctx)); /* rail-off time: just before the release call */
    amusant_tx_sampler_report(&x->smp, x->sampling, &x->report);
    x->report.failed_reads = x->smp.failed_reads;
    x->report_ready = true;
}

bool amusant_ir_ext_tx_take_report(amusant_ir_ext_tx_t *x, amusant_tx_report_t *out)
{
    if (!x || !x->report_ready) {
        return false;
    }
    x->report_ready = false;
    x->send_active = false;
    if (out) {
        *out = x->report;
    }
    return true;
}

void amusant_ir_ext_tx_set_sampling(amusant_ir_ext_tx_t *x, bool on)
{
    if (x) {
        x->sampling = on;
    }
}

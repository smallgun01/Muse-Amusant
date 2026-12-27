/*
 * Amusant v2: built-in fixed long IR frames (host-testable, no ESP-IDF). Compiled only with CONFIG_AMUSANT_IR_PRESETS
 * (components/amusant/CMakeLists.txt). See amusant_ir_long.h and docs/v2/ir-tx-presets.md.
 */
#include "amusant_ir_long.h"
#include <string.h>

/*
 * HITACHI_AC344 payloads (43 bytes, 344 bits), generated offline by scripts/v2/ir/hitachi_ac344.py at commit c46828f:
 *   build(power=True)  -> ON  (cool, 26 C, fan auto, button POWER)
 *   build(power=False) -> OFF (the same with the power bit cleared)
 * tests/v2/test_hitachi_ac344.py regenerates them and compares with this table, so the two cannot drift.
 */
static const uint8_t k_ac344_on[43] = {
    0x01, 0x10, 0x00, 0x40, 0xBF, 0xFF, 0x00, 0xCC, 0x33, 0x92, 0x6D, 0x13, 0xEC, 0x68, 0x97, 0x00, 0xFF, 0x00, 0xFF,
    0x00, 0xFF, 0x00, 0xFF, 0x00, 0xFF, 0x53, 0xAC, 0xF1, 0x0E, 0x00, 0xFF, 0x00, 0xFF, 0x80, 0x7F, 0x03, 0xFC, 0x00,
    0xFF, 0x00, 0xFF, 0x00, 0xFF,
};
static const uint8_t k_ac344_off[43] = {
    0x01, 0x10, 0x00, 0x40, 0xBF, 0xFF, 0x00, 0xCC, 0x33, 0x92, 0x6D, 0x13, 0xEC, 0x68, 0x97, 0x00, 0xFF, 0x00, 0xFF,
    0x00, 0xFF, 0x00, 0xFF, 0x00, 0xFF, 0x53, 0xAC, 0xE1, 0x1E, 0x00, 0xFF, 0x00, 0xFF, 0x80, 0x7F, 0x03, 0xFC, 0x00,
    0xFF, 0x00, 0xFF, 0x00, 0xFF,
};
static const amusant_long_frame_t k_frames[] = {
    {AMUSANT_LONG_PROTO_HITACHI_AC344, 1, k_ac344_on},
    {AMUSANT_LONG_PROTO_HITACHI_AC344, 2, k_ac344_off},
};
/* Timings as in the generator (public IRremoteESP8266 sendHitachiAC values): header 3300/1700, bit mark 400, zero 500, one 1250, stop mark 400,
 * gap 100 ms, 38 kHz at 50 % duty. */
static const amusant_long_proto_t k_protos[] = {
    {AMUSANT_LONG_PROTO_HITACHI_AC344, 3300, 1700, 400, 500, 1250, 400, 100000u, 38000u, 50, 43},
};
const amusant_long_proto_t *amusant_long_proto(uint8_t proto)
{
    for (size_t i = 0; i < sizeof(k_protos) / sizeof(k_protos[0]); i++) {
        if (k_protos[i].proto == proto) {
            return &k_protos[i];
        }
    }
    return NULL;
}
size_t amusant_long_count(void)
{
    return sizeof(k_frames) / sizeof(k_frames[0]);
}
const amusant_long_frame_t *amusant_long_at(size_t idx)
{
    return idx < amusant_long_count() ? &k_frames[idx] : NULL;
}
const amusant_long_frame_t *amusant_long_find(uint16_t ref)
{
    for (size_t i = 0; i < amusant_long_count(); i++) {
        if ((uint16_t)((uint16_t)k_frames[i].proto << 8 | k_frames[i].id) == ref) {
            return &k_frames[i];
        }
    }
    return NULL;
}
uint32_t amusant_long_header_word(const amusant_long_proto_t *p)
{
    return amusant_rmt_word(p->hdr_mark_us, true, p->hdr_space_us, false);
}
void amusant_long_bit_words(const amusant_long_proto_t *p, uint32_t *bit0, uint32_t *bit1)
{
    *bit0 = amusant_rmt_word(p->bit_mark_us, true, p->zero_space_us, false);
    *bit1 = amusant_rmt_word(p->bit_mark_us, true, p->one_space_us, false);
}
size_t amusant_long_stop_words(const amusant_long_proto_t *p, uint32_t out[AMUSANT_LONG_STOP_WORDS_MAX])
{
    uint32_t first = p->gap_us > AMUSANT_RMT_DURATION_MAX ? AMUSANT_RMT_DURATION_MAX : p->gap_us;
    size_t n = 0;
    out[n++] = amusant_rmt_word(p->stop_mark_us, true, first, false);
    uint32_t rest = p->gap_us - first;
    while (rest > 0 && n < AMUSANT_LONG_STOP_WORDS_MAX) {
        uint32_t d0 = rest > 2u * AMUSANT_RMT_DURATION_MAX ? AMUSANT_RMT_DURATION_MAX : (rest + 1u) / 2u;
        uint32_t d1 = rest > 2u * AMUSANT_RMT_DURATION_MAX ? AMUSANT_RMT_DURATION_MAX : rest - d0;
        if (d1 == 0) {
            d1 = 1; /* a zero duration would end the transmission early */
        }
        out[n++] = amusant_rmt_word(d0, false, d1, false);
        rest = rest > d0 + d1 ? rest - d0 - d1 : 0;
    }
    return n;
}
size_t amusant_long_expand(const amusant_long_frame_t *f, uint32_t *words, size_t cap)
{
    const amusant_long_proto_t *p = f ? amusant_long_proto(f->proto) : NULL;
    uint32_t stop[AMUSANT_LONG_STOP_WORDS_MAX];
    if (!p || !words) {
        return 0;
    }
    size_t ns = amusant_long_stop_words(p, stop);
    size_t need = 1u + (size_t)p->payload_len * 8u + ns;
    if (cap < need) {
        return 0;
    }
    uint32_t b0, b1;
    amusant_long_bit_words(p, &b0, &b1);
    size_t n = 0;
    words[n++] = amusant_long_header_word(p);
    for (size_t i = 0; i < p->payload_len; i++) {
        for (unsigned bit = 0; bit < 8; bit++) { /* LSB first */
            words[n++] = (f->bytes[i] >> bit) & 1u ? b1 : b0;
        }
    }
    for (size_t i = 0; i < ns; i++) {
        words[n++] = stop[i];
    }
    return n;
}
amusant_status_t amusant_long_tx_run_bytes(const amusant_long_tx_ops_t *ops, uint8_t proto, const uint8_t *bytes,
                                           size_t len, uint32_t timeout_ms)
{
    const amusant_long_proto_t *p = amusant_long_proto(proto);
    if (!ops || !p || !bytes || len != p->payload_len || p->payload_len > AMUSANT_LONG_PAYLOAD_MAX) {
        return AMUSANT_INVALID;
    }
    amusant_long_plan_t plan;
    memset(&plan, 0, sizeof(plan));
    void *composite = NULL;
    bool started = false;
    uint32_t b0, b1;
    amusant_status_t st = ops->set_carrier(ops->ctx, p->carrier_hz, p->duty_pct);
    if (st != AMUSANT_OK) {
        return st;
    }
    plan.payload = ops->alloc(ops->ctx, p->payload_len);
    if (!plan.payload) {
        return AMUSANT_RESOURCE_LOW;
    }
    memcpy(plan.payload, bytes, p->payload_len);
    plan.len = p->payload_len;
    plan.header_word = amusant_long_header_word(p);
    plan.n_stop = amusant_long_stop_words(p, plan.stop_words);
    amusant_long_bit_words(p, &b0, &b1);
    st = ops->new_copy(ops->ctx, &plan.hdr_enc);
    if (st == AMUSANT_OK) {
        st = ops->new_bytes(ops->ctx, b0, b1, &plan.bytes_enc);
    }
    if (st == AMUSANT_OK) {
        st = ops->new_copy(ops->ctx, &plan.stop_enc);
    }
    if (st == AMUSANT_OK) {
        st = ops->new_composite(ops->ctx, &plan, &composite);
    }
    if (st == AMUSANT_OK) {
        started = true;
        st = ops->transmit(ops->ctx, composite, plan.payload, plan.len);
    }
    if (st == AMUSANT_OK) {
        st = ops->wait(ops->ctx, timeout_ms);
    }
    if (started) {
        if (st != AMUSANT_OK) {
            ops->stop(ops->ctx); /* the driver may still read the payload copy */
        }
        ops->del_encoder(ops->ctx, composite); /* deletes the three it owns */
    } else {
        if (plan.stop_enc) {
            ops->del_encoder(ops->ctx, plan.stop_enc);
        }
        if (plan.bytes_enc) {
            ops->del_encoder(ops->ctx, plan.bytes_enc);
        }
        if (plan.hdr_enc) {
            ops->del_encoder(ops->ctx, plan.hdr_enc);
        }
    }
    ops->release(ops->ctx, plan.payload);
    return st;
}
amusant_status_t amusant_long_tx_run(const amusant_long_tx_ops_t *ops, uint16_t ref, uint32_t timeout_ms)
{
    const amusant_long_frame_t *f = amusant_long_find(ref);
    const amusant_long_proto_t *p = f ? amusant_long_proto(f->proto) : NULL;
    if (!p) {
        return AMUSANT_INVALID;
    }
    return amusant_long_tx_run_bytes(ops, f->proto, f->bytes, p->payload_len, timeout_ms);
}
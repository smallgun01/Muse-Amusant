/*
 * Amusant v2: learned long-frame decoder & validator (task 24, host-testable, no ESP-IDF).
 * Compiled only with CONFIG_AMUSANT_IR_LEARN_LONG (components/amusant/CMakeLists.txt).
 */
#include "amusant_ir_learn_long.h"

#include <stdio.h>
#include <string.h>

/*
 * HITACHI_AC344 timing windows (non-overlapping zero/one spaces).
 * Covers BOTH:
 *   - nominal TX encoder (amusant_ir_long.c): hdr 3300/1700, mark 400, zero 500, one 1250, stop 400
 *   - verified RF09T1 + IRM-3638N3 RX dumps (docs/v2/ir-ext-rx.md, 2026-12-26):
 *       hdr 3458-3460/1642-1648, mark 459-512, zero 383-474, one 1165-1236, stop 487
 */
static const amusant_learnlong_proto_t k_learn_protos[] = {
    {
        .proto = AMUSANT_LONG_PROTO_HITACHI_AC344,
        .carrier_hz = 38000u,
        .payload_len = 43u,
        .expected_pairs = 346u, /* 1 header + 43*8 bits + 1 stop */
        .hdr_mark_min_us = 2600u,
        .hdr_mark_max_us = 4200u,
        .hdr_space_min_us = 1200u,
        .hdr_space_max_us = 2200u,
        .bit_mark_min_us = 250u,
        .bit_mark_max_us = 700u,
        .zero_space_min_us = 250u,
        .zero_space_max_us = 750u,
        .one_space_min_us = 950u,
        .one_space_max_us = 1650u,
        .stop_mark_min_us = 250u,
        .stop_mark_max_us = 700u,
    },
};

static const char *const k_result_names[AMUSANT_LEARNLONG_RESULT_COUNT_] = {
    "ok",
    "empty",
    "bad_arg",
    "bad_level",
    "too_long",
    "too_many_pairs",
    "repeat_only",
    "bad_length",
    "unsupported_carrier",
    "bad_header",
    "bad_timing",
    "bad_check",
};

const char *amusant_learnlong_result_name(amusant_learnlong_result_t r)
{
    return ((int)r >= 0 && r < AMUSANT_LEARNLONG_RESULT_COUNT_) ? k_result_names[r] : "bad_arg";
}

const amusant_learnlong_proto_t *amusant_learnlong_proto(uint8_t proto)
{
    for (size_t i = 0; i < sizeof(k_learn_protos) / sizeof(k_learn_protos[0]); i++) {
        if (k_learn_protos[i].proto == proto) {
            return &k_learn_protos[i];
        }
    }
    return NULL;
}

static bool in_range(uint32_t v, uint32_t lo, uint32_t hi)
{
    return v >= lo && v <= hi;
}

amusant_learnlong_result_t amusant_learnlong_validate_bytes(uint8_t proto, const uint8_t *bytes, size_t len)
{
    const amusant_learnlong_proto_t *p = amusant_learnlong_proto(proto);
    if (!p || p->carrier_hz != AMUSANT_LONG_LEARN_CARRIER_HZ) {
        return AMUSANT_LEARNLONG_UNSUPPORTED_CARRIER;
    }
    if (!bytes || len > AMUSANT_LONG_LEARN_MAX_PAYLOAD) {
        return AMUSANT_LEARNLONG_BAD_ARG;
    }
    if (len != p->payload_len) {
        return AMUSANT_LEARNLONG_BAD_LENGTH;
    }
    if (proto == AMUSANT_LONG_PROTO_HITACHI_AC344) {
        /* Fixed header 01 10 00 (requirements 4.19 C4) */
        if (bytes[0] != 0x01u || bytes[1] != 0x10u || bytes[2] != 0x00u) {
            return AMUSANT_LEARNLONG_BAD_CHECK;
        }
        /* Every pair (3,4), (5,6), ..., (41,42) must be bitwise complements (req 4.19 C1). */
        for (size_t i = 3; i + 1 < len; i += 2) {
            if ((uint8_t)(bytes[i] ^ bytes[i + 1]) != 0xFFu) {
                return AMUSANT_LEARNLONG_BAD_CHECK;
            }
        }
    }
    return AMUSANT_LEARNLONG_OK;
}

amusant_learnlong_result_t amusant_learnlong_decode(const uint32_t *words, size_t n, bool mark_level,
                                                    amusant_learnlong_frame_t *out)
{
    if (!out) {
        return AMUSANT_LEARNLONG_BAD_ARG;
    }
    memset(out, 0, sizeof(*out));
    if (n == 0) {
        return AMUSANT_LEARNLONG_EMPTY;
    }
    if (!words) {
        return AMUSANT_LEARNLONG_BAD_ARG;
    }

    size_t pairs = 0;
    uint64_t total_us = 0;
    for (size_t i = 0; i < n; i++) {
        uint32_t w = words[i];
        uint32_t d0 = w & 0x7FFFu;
        uint32_t d1 = (w >> 16) & 0x7FFFu;
        bool l0 = ((w >> 15) & 1u) != 0;
        bool l1 = ((w >> 31) & 1u) != 0;
        if (d0 == 0 || l0 != mark_level || (d1 != 0 && l1 == mark_level)) {
            return AMUSANT_LEARNLONG_BAD_LEVEL;
        }
        pairs++;
        if (pairs > AMUSANT_LONG_LEARN_MAX_PAIRS) {
            return AMUSANT_LEARNLONG_TOO_MANY_PAIRS;
        }
        total_us += d0;
        if (d1 != 0) {
            total_us += d1;
        }
        if (total_us > AMUSANT_LONG_LEARN_MAX_DURATION_US) {
            return AMUSANT_LEARNLONG_TOO_LONG;
        }
        if (d1 == 0) {
            if (i + 1 != n) {
                return AMUSANT_LEARNLONG_BAD_LEVEL; /* symbols after end marker */
            }
            break;
        }
    }

    if (pairs == AMUSANT_NEC_REPEAT_PAIRS) {
        uint32_t hm = words[0] & 0x7FFFu;
        uint32_t hs = (words[0] >> 16) & 0x7FFFu;
        if (in_range(hm, AMUSANT_NEC_LEADER_MARK_MIN, AMUSANT_NEC_LEADER_MARK_MAX) &&
            in_range(hs, AMUSANT_NEC_REPEAT_SPACE_MIN, AMUSANT_NEC_REPEAT_SPACE_MAX)) {
            return AMUSANT_LEARNLONG_REPEAT_ONLY;
        }
        return AMUSANT_LEARNLONG_BAD_LENGTH;
    }

    const amusant_learnlong_proto_t *p = NULL;
    for (size_t i = 0; i < sizeof(k_learn_protos) / sizeof(k_learn_protos[0]); i++) {
        if (k_learn_protos[i].expected_pairs == pairs) {
            p = &k_learn_protos[i];
            break;
        }
    }
    if (!p) {
        return AMUSANT_LEARNLONG_BAD_LENGTH;
    }
    if (p->carrier_hz != AMUSANT_LONG_LEARN_CARRIER_HZ) {
        return AMUSANT_LEARNLONG_UNSUPPORTED_CARRIER;
    }

    uint32_t hdr_mark = words[0] & 0x7FFFu;
    uint32_t hdr_space = (words[0] >> 16) & 0x7FFFu;
    if (!in_range(hdr_mark, p->hdr_mark_min_us, p->hdr_mark_max_us) ||
        !in_range(hdr_space, p->hdr_space_min_us, p->hdr_space_max_us)) {
        return AMUSANT_LEARNLONG_BAD_HEADER;
    }

    uint8_t decoded[AMUSANT_LONG_LEARN_MAX_PAYLOAD];
    memset(decoded, 0, sizeof(decoded));
    for (size_t byte_idx = 0; byte_idx < p->payload_len; byte_idx++) {
        uint8_t val = 0;
        for (unsigned bit = 0; bit < 8; bit++) {
            uint32_t w = words[1u + byte_idx * 8u + bit];
            uint32_t m = w & 0x7FFFu;
            uint32_t sp = (w >> 16) & 0x7FFFu;
            if (!in_range(m, p->bit_mark_min_us, p->bit_mark_max_us)) {
                return AMUSANT_LEARNLONG_BAD_TIMING;
            }
            if (in_range(sp, p->one_space_min_us, p->one_space_max_us)) {
                val |= (uint8_t)(1u << bit); /* LSB first */
            } else if (!in_range(sp, p->zero_space_min_us, p->zero_space_max_us)) {
                return AMUSANT_LEARNLONG_BAD_TIMING;
            }
        }
        decoded[byte_idx] = val;
    }

    uint32_t stop_mark = words[pairs - 1u] & 0x7FFFu;
    if (!in_range(stop_mark, p->stop_mark_min_us, p->stop_mark_max_us)) {
        return AMUSANT_LEARNLONG_BAD_TIMING;
    }

    amusant_learnlong_result_t vst = amusant_learnlong_validate_bytes(p->proto, decoded, p->payload_len);
    if (vst != AMUSANT_LEARNLONG_OK) {
        return vst;
    }

    out->proto = p->proto;
    out->len = p->payload_len;
    memcpy(out->bytes, decoded, p->payload_len);
    return AMUSANT_LEARNLONG_OK;
}

int amusant_learnlong_format_hex(const amusant_learnlong_frame_t *rec, char *out, size_t cap)
{
    if (!rec || !out || cap == 0) {
        return -1;
    }
    if (amusant_learnlong_validate_bytes(rec->proto, rec->bytes, rec->len) != AMUSANT_LEARNLONG_OK) {
        return -1;
    }
    int n = snprintf(out, cap, "proto=%u len=%u bytes=", (unsigned)rec->proto, (unsigned)rec->len);
    if (n < 0 || (size_t)n >= cap) {
        return -1;
    }
    size_t pos = (size_t)n;
    for (size_t i = 0; i < rec->len; i++) {
        if (pos + 2 >= cap) {
            out[0] = '\0';
            return -1;
        }
        int k = snprintf(out + pos, cap - pos, "%02X", (unsigned)rec->bytes[i]);
        if (k != 2) {
            out[0] = '\0';
            return -1;
        }
        pos += 2;
    }
    return (int)pos;
}

/*
 * Amusant v2: raw IR timing dump formatter (host-testable, no ESP-IDF). Compiled only with
 * CONFIG_AMUSANT_IR_RAW_DUMP (components/amusant/CMakeLists.txt); the file is empty without it.
 */
#include "amusant_ir_dump.h"

#if CONFIG_AMUSANT_IR_RAW_DUMP
#include <stdio.h>

#include "amusant_ir_bench.h" /* AMUSANT_IR_WORD */

const char *amusant_ir_dump_reason_name(amusant_ir_dump_reason_t r)
{
    switch (r) {
    case AMUSANT_IR_DUMP_END_TIME: return "time";
    case AMUSANT_IR_DUMP_END_MAX: return "max";
    case AMUSANT_IR_DUMP_END_CANCELLED: return "cancelled";
    case AMUSANT_IR_DUMP_END_PREEMPTED: return "preempted";
    case AMUSANT_IR_DUMP_END_IO_ERROR: return "io_error";
    default: return "invalid";
    }
}

/* Level/duration pair k (0-based) of the capture; false at the end marker or past the last symbol. */
static bool entry(const uint32_t *words, size_t n, size_t k, unsigned *lvl, unsigned *dur)
{
    size_t i = k / 2;
    if (i >= n) {
        return false;
    }
    uint32_t w = words[i];
    if (k % 2 == 0) {
        *lvl = (w >> 15) & 1u;
        *dur = w & 0x7FFFu;
    } else {
        *lvl = (w >> 31) & 1u;
        *dur = (w >> 16) & 0x7FFFu;
    }
    return *dur != 0;
}

size_t amusant_ir_dump_emit(uint32_t seq, uint32_t t_ms, const uint32_t *words, size_t n, char *line, size_t cap,
                            amusant_ir_dump_write_fn write, void *ctx)
{
    if (!line || !write || cap < AMUSANT_IR_DUMP_LINE_MAX || (n && !words)) {
        return 0;
    }
    size_t total = 0; /* entries before the end marker */
    unsigned l = 0, d = 0;
    while (entry(words, n, total, &l, &d)) {
        total++;
    }
    size_t parts = total ? (total + AMUSANT_IR_DUMP_PER_LINE - 1) / AMUSANT_IR_DUMP_PER_LINE : 1;
    for (size_t p = 0; p < parts; p++) {
        int len = snprintf(line, cap, "@" AMUSANT_IR_WORD ".raw seq=%u part=%u/%u t_ms=%u n=%u [", (unsigned)seq,
                           (unsigned)(p + 1), (unsigned)parts, (unsigned)t_ms, (unsigned)n);
        size_t first = p * AMUSANT_IR_DUMP_PER_LINE;
        for (size_t k = first; k < total && k < first + AMUSANT_IR_DUMP_PER_LINE && len > 0 && (size_t)len < cap - 12;
             k++) {
            entry(words, n, k, &l, &d);
            len += snprintf(line + len, cap - (size_t)len, "%s%u:%u", k > first ? "," : "", l, d);
        }
        if (len < 0 || (size_t)len >= cap - 3) {
            return 0;
        }
        line[len++] = ']';
        line[len++] = '\n';
        line[len] = '\0';
        write(ctx, line);
    }
    return parts;
}

int amusant_ir_dump_format_end(char *buf, size_t cap, unsigned captures, unsigned dropped, amusant_ir_dump_reason_t r)
{
    int len = snprintf(buf, cap, "@" AMUSANT_IR_WORD ".raw end captures=%u dropped=%u reason=%s\n", captures, dropped,
                       amusant_ir_dump_reason_name(r));
    return len > 0 && (size_t)len < cap ? len : -1;
}
#endif

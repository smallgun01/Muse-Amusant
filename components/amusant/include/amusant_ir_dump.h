/*
 * Amusant v2: raw IR timing dump (bench diagnostic, CONFIG_AMUSANT_IR_RAW_DUMP; docs/v2/ir-raw-dump.md).
 *
 * Wired bench word ">amusant.ir dump <seconds>" only. The service (amusant_ir.c) claims the same leases and the same
 * EXT_5V rail as a learn, arms the receiver with a larger buffer, re-arms immediately after each capture and hands every
 * capture to the port, which prints it in full as bounded chunked lines (this file's formatter):
 *   @amusant.ir.raw seq=<n> part=<k>/<m> t_ms=<rel> n=<symbols> [l:d,l:d,...]
 *   @amusant.ir.raw end captures=<n> dropped=<n> reason=<time|max|cancelled|preempted|io_error>
 * Timing values only: levels and microsecond durations, never a decoded address or command. Plain C, no ESP-IDF.
 * The constants and the reason enum are always visible; every function exists only with the gate.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define AMUSANT_IR_DUMP_MIN_MS 5000u    /* the word takes 5..60 seconds */
#define AMUSANT_IR_DUMP_MAX_MS 60000u
#define AMUSANT_IR_DUMP_MAX_CAPTURES 80u /* captures printed per session, then the session ends (reason=max) */
#define AMUSANT_IR_DUMP_RX_WORDS 512u    /* receive buffer in symbols (learn keeps AMUSANT_IR_RX_MAX_WORDS) */
#define AMUSANT_IR_DUMP_PER_LINE 36u     /* "l:d" entries per chunk: at most 8 chars each */
#define AMUSANT_IR_DUMP_LINE_MAX 448u    /* buffer for one chunk line (header ~70 + 36 * 8 + newline) */

typedef enum {
    AMUSANT_IR_DUMP_END_TIME = 0, /* the requested time ran out */
    AMUSANT_IR_DUMP_END_MAX,      /* AMUSANT_IR_DUMP_MAX_CAPTURES printed */
    AMUSANT_IR_DUMP_END_CANCELLED,
    AMUSANT_IR_DUMP_END_PREEMPTED, /* audio took over */
    AMUSANT_IR_DUMP_END_IO_ERROR,  /* the receiver could not be re-armed or read */
    AMUSANT_IR_DUMP_END_COUNT_
} amusant_ir_dump_reason_t;

#if CONFIG_AMUSANT_IR_RAW_DUMP
typedef void (*amusant_ir_dump_write_fn)(void *ctx, const char *line);

const char *amusant_ir_dump_reason_name(amusant_ir_dump_reason_t r);
/* Formats one capture as chunk lines (each ends in a newline, at most cap - 1 chars) and passes each to write(). The
 * capture ends at the first zero-duration half symbol (the RMT end marker) or after n symbols. Returns the number of
 * chunks written (always at least 1), or 0 when cap is too small for a chunk. */
size_t amusant_ir_dump_emit(uint32_t seq, uint32_t t_ms, const uint32_t *words, size_t n, char *line, size_t cap,
                            amusant_ir_dump_write_fn write, void *ctx);
/* "@amusant.ir.raw end captures=<n> dropped=<n> reason=<name>\n"; returns the length or -1 if it does not fit. */
int amusant_ir_dump_format_end(char *buf, size_t cap, unsigned captures, unsigned dropped, amusant_ir_dump_reason_t r);
#endif

#ifdef __cplusplus
}
#endif

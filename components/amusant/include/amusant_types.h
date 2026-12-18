/*
 * Amusant v2 (Jellii Unleashed): shared status codes for the action broker,
 * the lease manager and the IR service. Plain C, no ESP-IDF dependency, so
 * host tests build it (tests/v2/amusant_ir_test.c).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Stable result codes (design "Action broker / policy / leases"). A status
 * describes what the firmware did, never the state of an appliance:
 * AMUSANT_SENT means the RMT transmission finished, not that a TV changed. */
typedef enum {
    AMUSANT_OK = 0,
    AMUSANT_SENT,          /* IR transmission completed by the driver */
    AMUSANT_PENDING,       /* accepted / still running; a terminal result follows */
    AMUSANT_INVALID,       /* malformed argument or signal */
    AMUSANT_NOT_FOUND,     /* unknown record ID */
    AMUSANT_DENIED,        /* policy, source, session or safety gate refused it */
    AMUSANT_BUSY,          /* resource held, queue full, rate limit, audio active */
    AMUSANT_TIMEOUT,       /* deadline passed */
    AMUSANT_UNAVAILABLE,   /* hardware or rail missing or failed closed */
    AMUSANT_RESOURCE_LOW,  /* allocation failed */
    AMUSANT_IO_ERROR,      /* driver or bus error */
    AMUSANT_UNSUPPORTED,   /* feature compiled out or disabled */
    AMUSANT_CANCELLED,     /* cancelled by the local owner */
    AMUSANT_PREEMPTED,     /* a higher-priority owner (audio) took over */
    AMUSANT_STATUS_COUNT_
} amusant_status_t;

static inline const char *amusant_status_name(amusant_status_t s)
{
    static const char *const names[AMUSANT_STATUS_COUNT_] = {
        "ok", "sent", "pending", "invalid", "not_found", "denied", "busy", "timeout",
        "unavailable", "resource_low", "io_error", "unsupported", "cancelled", "preempted",
    };
    return ((int)s >= 0 && s < AMUSANT_STATUS_COUNT_) ? names[s] : "invalid";
}

/* Wrap-safe monotonic millisecond comparison: true if a is at or after b. */
static inline bool amusant_time_reached(uint32_t now_ms, uint32_t deadline_ms)
{
    return (int32_t)(now_ms - deadline_ms) >= 0;
}

#ifdef __cplusplus
}
#endif

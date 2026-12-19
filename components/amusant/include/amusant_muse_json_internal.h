/* Internal to components/amusant and the host tests (not for the upstream seams). */
#pragma once

#include "amusant_muse.h"
#include "amusant_muse_json.h"

#ifdef __cplusplus
extern "C" {
#endif

struct cJSON;

/* The send function used by the core's asynchronous results (set per command). */
void amusant_muse_json_set_send(amusant_muse_send_fn send);

/* amusant_muse_command() on a given core instance. */
struct cJSON *amusant_muse_json_handle(amusant_muse_t *m, const char *command, struct cJSON *params,
                                       const char *request_id, uint64_t gen);

/* The core's port.send implementation. */
void amusant_muse_json_port_send(void *ctx, uint64_t gen, const char *request_id, const char *json);

#ifdef __cplusplus
}
#endif

/*
 * Amusant v2: cJSON adapter for the Muse IR commands (amusant_muse_json.h).
 * No ESP-IDF dependency (host tests compile it with the SDK's cJSON). The
 * singleton wrapper amusant_muse_command() lives in amusant_muse_esp.c; this
 * file holds everything that parses or builds JSON.
 */
#include <stdlib.h>
#include <string.h>

#include "amusant_muse.h"
#include "amusant_muse_json.h"
#include "amusant_muse_json_internal.h"
#include "cJSON.h"

static amusant_muse_send_fn s_send;

void amusant_muse_json_set_send(amusant_muse_send_fn send)
{
    s_send = send;
}

static cJSON *error_object(const char *code, const char *message)
{
    char buf[256];
    amusant_muse_error_json(buf, sizeof(buf), code, message);
    cJSON *r = cJSON_Parse(buf);
    return r ? r : cJSON_CreateObject();
}

void amusant_muse_advertise(cJSON *commands)
{
    const amusant_muse_command_def_t *defs = amusant_muse_command_defs();
    for (size_t i = 0; i < AMUSANT_MUSE_COMMAND_COUNT; i++) {
        cJSON *command = cJSON_CreateObject();
        cJSON *required = cJSON_CreateObject();
        if (!command || !required) {
            cJSON_Delete(command);
            cJSON_Delete(required);
            return; /* out of memory: register without it rather than fail the registration */
        }
        if (defs[i].param) {
            cJSON *param = cJSON_CreateObject();
            if (param) {
                cJSON_AddStringToObject(param, "type", "string");
                cJSON_AddStringToObject(param, "description", defs[i].param_desc);
                cJSON_AddItemToObject(required, defs[i].param, param);
            }
        }
        cJSON_AddStringToObject(command, "description", defs[i].description);
        cJSON_AddItemToObject(command, "required", required);
        cJSON_AddItemToObject(command, "optional", cJSON_CreateObject());
        cJSON_AddItemToObject(commands, defs[i].name, command);
    }
}

/* Reads the parameters into bounded facts; the core decides. */
static amusant_muse_args_t read_args(cJSON *params, bool want_id)
{
    amusant_muse_args_t a = {.params_ok = true, .id = NULL, .id_is_string = false};
    if (!params) {
        return a; /* upstream passes NULL when params is absent or not an object */
    }
    if (!cJSON_IsObject(params)) {
        a.params_ok = false;
        return a;
    }
    int n = 0;
    for (cJSON *c = params->child; c; c = c->next) {
        n++;
        if (want_id && c->string && strcmp(c->string, "id") == 0) {
            a.id_is_string = cJSON_IsString(c) && c->valuestring != NULL;
            a.id = a.id_is_string ? c->valuestring : "";
        } else {
            a.params_ok = false; /* an unknown parameter */
        }
    }
    if (want_id && (n != 1 || !a.id)) {
        a.params_ok = false;
    }
    if (!want_id && n != 0) {
        a.params_ok = false;
    }
    return a;
}

cJSON *amusant_muse_json_handle(amusant_muse_t *m, const char *command, cJSON *params, const char *request_id,
                                uint64_t gen)
{
    bool is_send = command && strcmp(command, AMUSANT_MUSE_CMD_SEND) == 0;
    amusant_muse_args_t args = read_args(params, is_send);
    char *out = malloc(AMUSANT_MUSE_RESULT_MAX);
    if (!out) {
        return error_object("resource_low", "out of memory");
    }
    cJSON *result;
    if (amusant_muse_handle(m, command, &args, request_id, gen, out, AMUSANT_MUSE_RESULT_MAX)) {
        result = cJSON_Parse(out);
        if (!result) {
            result = error_object("failed", "could not build the result");
        }
    } else {
        result = cJSON_CreateObject();
        if (result) {
            cJSON_AddBoolToObject(result, "_async", true);
        }
    }
    free(out);
    return result;
}

/* The core's port.send: parse the text and hand it to upstream (takes ownership). */
void amusant_muse_json_port_send(void *ctx, uint64_t gen, const char *request_id, const char *json)
{
    (void)ctx;
    cJSON *r = cJSON_Parse(json);
    if (!r) {
        r = error_object("failed", "could not build the result");
    }
    if (s_send) {
        s_send(gen, request_id, r);
    } else {
        cJSON_Delete(r);
    }
}

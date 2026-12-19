/*
 * Amusant v2 (Jellii Unleashed): cJSON adapter and ESP binding of the Muse IR
 * commands (G1 task 6, CONFIG_AMUSANT_IR_MUSE). These are the only functions
 * the upstream seams (patch 0006) call:
 *
 *   noise_control.cpp  build_register_json():  amusant_muse_advertise(commands)
 *   noise_control.cpp  new session generation: amusant_muse_session_started(gen)
 *   app.c              on_ws_command():        amusant_muse_handles() / amusant_muse_command()
 *
 * Header-light on purpose: it is included from C and C++ and does not pull in
 * the broker or store headers.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

struct cJSON;

#ifdef __cplusplus
extern "C" {
#endif

/* Upstream's noise_ctrl_send_command_result(), passed in by the seam so this
 * component does not depend on main. Takes ownership of `result`. */
typedef void (*amusant_muse_send_fn)(uint64_t session_gen, const char *request_id, struct cJSON *result);

/* Adds ir.list and ir.send to link.register's commands_v2 object, in the
 * same shape as upstream's add_command(): description, required, optional. */
void amusant_muse_advertise(struct cJSON *commands);

/* true for the names advertised above (the one table). */
bool amusant_muse_handles(const char *command);

/* The command, on the session task: returns a result now ({"ok":...}), or
 * {"_async":true} after which exactly one result follows through `send`.
 * Never waits for hardware. */
struct cJSON *amusant_muse_command(const char *command, struct cJSON *params, const char *request_id,
                                   uint64_t session_gen, amusant_muse_send_fn send);

/* A new Link session generation (both the Wi-Fi and the BLE session): queued
 * Muse work of older generations will not run. Allocates nothing. */
void amusant_muse_session_started(uint64_t session_gen);

/* The on-device opt-in (Tools): off at every boot, RAM only. */
bool amusant_muse_esp_enabled(void);
void amusant_muse_esp_set_enabled(bool enabled);

#ifdef __cplusplus
}
#endif

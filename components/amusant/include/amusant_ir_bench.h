/*
 * Amusant v2 (Jellii Unleashed): wired-only IR bench console word
 * (CONFIG_AMUSANT_IR_BENCH, developer profile; docs/v2/ir-service.md 8).
 *
 *   >amusant.ir status   state, leases, policy, counters (no hardware access)
 *   >amusant.ir learn    one bounded learn (10 s); prints a 16-bit tag, never the code
 *   >amusant.ir cancel   cancels the running learn
 *   >amusant.ir send     sends the frame learned in this boot (RAM only, never saved)
 *   >amusant.ir sendcap <id> [nosample]   (both CONFIG_AMUSANT_IR_EXT_TX and CONFIG_AMUSANT_IR_EXT_RX only) arms the external
 *                        receiver, sends the named stored record or preset on every emitter, captures it and prints the
 *                        comparison with the frame sent (docs/v2/ir-ext-tx.md). Wired only, bench source only.
 *
 * Same positive wired check as amusant.diag (amusant_diag_wired_source):
 * the wired console task and not a Nordic UART line. Learn and send also
 * pass every IR service gate, including CONFIG_AMUSANT_IR_RAIL_ALLOWED.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "amusant_nec.h"
#if CONFIG_AMUSANT_IR_EXT_TX
#include "amusant_ir_ext_tx.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define AMUSANT_IR_WORD "amusant.ir"

/* Returns false if the line is not an amusant.ir word. */
bool amusant_ir_bench_console(const char *line, bool not_wireless);

/* Rejected-capture diagnostic (amusant_ir_port_t.rx_diag): one bounded wired line
 *   @amusant.ir.rx n=<symbols> first=[l0:d0,l1:d1,...] reason=<name> pin=<0|1>
 * with raw RMT levels and microsecond durations only (at most 12 symbols). Never a decoded
 * address or command, never sent over BLE, Link or Muse. */
void amusant_ir_bench_rx_diag(void *ctx, const uint32_t *words, size_t n, amusant_nec_result_t reason);

/* Per-learn summary (amusant_ir_port_t.rx_summary): exactly one bounded wired line per learn from any
 * source (bench word or Tools UI)
 *   @amusant.ir.rx summary status=<s> captures=<n> rejects=<n> reasons=[...] pin_pre=<l> pin_ms=[1:l,...] ...
 * with counts, GPIO42 levels, pad config and raw PMIC bytes only; never a decoded value. Resets the
 * per-learn reject counts. */
struct amusant_ir_learn_result;
void amusant_ir_bench_rx_summary(void *ctx, const struct amusant_ir_learn_result *res);
#if CONFIG_AMUSANT_IR_EXT_TX
/* Per-send vout5 sampling line (CONFIG_AMUSANT_IR_EXT_TX), one bounded wired line after every measured send from any source:
 *   @amusant.ir.tx sample samples=<n> vout5_min_mv=<mv> first=<mv> max=<mv> last=<mv> gap_max_us=<us> where=<on_first|between|last_off> failed_reads=<n> result=PASS|FAIL:<reasons>
 * Counts, millivolts and microseconds only. Never in a Muse reply, never on BLE or Link. */
void amusant_ir_bench_tx_report(const amusant_tx_report_t *rep);
#endif

#ifdef __cplusplus
}
#endif

/*
 * Amusant v2: curated IR transmit presets (amusant_ir_presets.h). Compiled only with CONFIG_AMUSANT_IR_PRESETS.
 *
 * Sources (paraphrased; the code values are facts about a remote's protocol, not the text of the database):
 *  - "AOC TV": the open IR database irdb (github.com/probonopd/irdb), codes/AOC/TV/0,189.csv. Protocol NEC,
 *    device 0, subdevice 189, functions KEY_POWER = 1 and KEY_MUTE = 4. In this codec that is the extended frame
 *    with the 16-bit address (subdevice << 8) | device = 0xBD00 and the command byte as the function number.
 *    irdb is distributed under its own terms (see its LICENSE); only these two numbers are used here.
 *    That file has no volume keys, so none is offered.
 *  - "TV POWER" (id infocus_power; labels are at most 9 characters, the Tools list line): NEC standard, address 0x24, command 0x16 (bytes 24 DB 16 E9). Decoded offline by interval decoding
 *    from the owner's own CCPRC027 remote (IR-decode note, docs/v2/ir-tx-presets.md section 2): high confidence, 8 captures
 *    held all 34 pulses and decode uniquely, 28 of 30 timing-consistent. Not yet confirmed on the TV itself.
 *  - "AC ON" / "AC OFF" (ids hitachi_ac_on / hitachi_ac_off): built-in fixed long frames HITACHI_AC344 (amusant_ir_long.c), generated offline, never sent
 *    from outside.
 *  - "IR TEST": address 0x00, command 0x00 (standard NEC), an arbitrary valid frame whose only purpose is a flash of
 *    the LED that a phone camera can see. It is not taken from any device's code table.
 */
#include "amusant_ir_presets.h"
#include "amusant_ir_long.h"

static const amusant_preset_t s_presets[] = {
    {"test", "IR TEST", AMUSANT_NEC_STANDARD, 0x0000, 0x00, 0, 0, "arbitrary NEC frame 0x00/0x00 for a camera check"},
    {"infocus_power", "TV POWER", AMUSANT_NEC_STANDARD, 0x0024, 0x16, 0, 0,
     "offline interval decode of the owner's CCPRC027 remote, NEC 0x24/0x16"},
    {"hitachi_ac_on", "AC ON", 0, 0, 0, AMUSANT_LONG_PROTO_HITACHI_AC344, 1,
     "built-in HITACHI_AC344 frame, power on, cool 26 C, fan auto (generator scripts/v2/ir/hitachi_ac344.py)"},
    {"hitachi_ac_off", "AC OFF", 0, 0, 0, AMUSANT_LONG_PROTO_HITACHI_AC344, 2,
     "built-in HITACHI_AC344 frame, power off (generator scripts/v2/ir/hitachi_ac344.py)"},
    {"aoc_power", "AOC POWER", AMUSANT_NEC_EXTENDED, 0xBD00, 0x01, 0, 0, "irdb AOC/TV 0,189 KEY_POWER"},
    {"aoc_mute", "AOC MUTE", AMUSANT_NEC_EXTENDED, 0xBD00, 0x04, 0, 0, "irdb AOC/TV 0,189 KEY_MUTE"},
};

size_t amusant_preset_count(void)
{
    return sizeof(s_presets) / sizeof(s_presets[0]);
}

const amusant_preset_t *amusant_preset_get(size_t idx)
{
    return idx < amusant_preset_count() ? &s_presets[idx] : NULL;
}

bool amusant_preset_frame(size_t idx, amusant_nec_frame_t *out)
{
    const amusant_preset_t *p = amusant_preset_get(idx);
    if (!p || !out) {
        return false;
    }
    if (p->long_proto) {
        amusant_nec_frame_t r = amusant_frame_make_long_ref(p->long_proto, p->long_id);
        if (!amusant_frame_is_long_ref(&r) || !amusant_long_find(r.address)) {
            return false;
        }
        *out = r;
        return true;
    }
    amusant_nec_frame_t f = {.address = p->address, .command = p->command, .variant = p->variant};
    if (!amusant_nec_frame_valid(&f)) {
        return false;
    }
    *out = f;
    return true;
}

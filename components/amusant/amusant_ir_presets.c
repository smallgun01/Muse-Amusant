/*
 * Amusant v2: curated IR transmit presets (amusant_ir_presets.h). Compiled only with CONFIG_AMUSANT_IR_PRESETS.
 *
 * Sources (paraphrased; the code values are facts about a remote's protocol, not the text of the database):
 *  - "AOC TV": the open IR database irdb (github.com/probonopd/irdb), codes/AOC/TV/0,189.csv. Protocol NEC,
 *    device 0, subdevice 189, functions KEY_POWER = 1 and KEY_MUTE = 4. In this codec that is the extended frame
 *    with the 16-bit address (subdevice << 8) | device = 0xBD00 and the command byte as the function number.
 *    irdb is distributed under its own terms (see its LICENSE); only these two numbers are used here.
 *    That file has no volume keys, so none is offered.
 *  - "IR TEST": address 0x00, command 0x00 (standard NEC), an arbitrary valid frame whose only purpose is a flash of
 *    the LED that a phone camera can see. It is not taken from any device's code table.
 */
#include "amusant_ir_presets.h"

static const amusant_preset_t s_presets[] = {
    {"test", "IR TEST", AMUSANT_NEC_STANDARD, 0x0000, 0x00, "arbitrary NEC frame 0x00/0x00 for a camera check"},
    {"aoc_power", "AOC POWER", AMUSANT_NEC_EXTENDED, 0xBD00, 0x01, "irdb AOC/TV 0,189 KEY_POWER"},
    {"aoc_mute", "AOC MUTE", AMUSANT_NEC_EXTENDED, 0xBD00, 0x04, "irdb AOC/TV 0,189 KEY_MUTE"},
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
    amusant_nec_frame_t f = {.address = p->address, .command = p->command, .variant = p->variant};
    if (!amusant_nec_frame_valid(&f)) {
        return false;
    }
    *out = f;
    return true;
}

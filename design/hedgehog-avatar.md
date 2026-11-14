# StickS3 hedgehog avatar

The original 64 × 64 hedgehog sprites are integrated into the StickS3 renderer by `patches/sticks3-hedgehog-animation.patch`. The selected state artwork is in [the state sheet](hedgehog-states.svg).

Idle blinks. A positive `pose->happy` selects four frames with raised forepaws and floating hearts, using Muse's existing happiness duration. Normal thinking uses its dedicated pose; the existing working modifier selects the six-frame forepaw loop. Listening animates ripples, speaking cycles mouth frames, error shows X eyes, and off fades the closed-eye pose. Speaking articulation remains timer-driven; audio-level articulation is deferred.

The sprite path is enabled only for StickS3. Palette-indexed frames are decoded into the existing 64 × 64 framebuffer when the frame changes. Input, pairing, networking and conversation state transitions remain on the existing paths.

Host checks cover frame sizes, distinct Happy and Working assets and state selection. On 2026-11-13, the Owner physically accepted the combined firmware: **Idle, Happy and Listening PASS**. Thinking/Working were not directly visible while Muse activity messages covered the face; Speaking was likewise hidden under full-screen reply captions. This text-first UI priority is intentional and accepted, not a broken animation. Error remains **DEFERRED** until naturally observed. Do not claim those hidden or deferred poses passed direct visual testing.

Related: #10

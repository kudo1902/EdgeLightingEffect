#ifndef _NEON_SCALE_CHECK_NOTCH_H_
#define _NEON_SCALE_CHECK_NOTCH_H_

namespace NeonScaleCheck
{
    /// `neon-scale-check notch [--dump DIR] [--frames F]`: how far the
    /// shipped blend of overlapping glows (premultiplied over, in z-order) is
    /// from the ideal, the emission of the rects summed BEFORE the one tone
    /// map (phase F0 of docs/design/neon-batch-plan.md).
    ///
    /// Four crossing scenes of two rects (same hue, red against green, two
    /// rotating rainbows, a one-sided glow with a cutoff), 1280 x 720 at
    /// scale 0.5. Each rect is rendered alone and its shared buffer
    /// (SharedBufferId::NEON: tone-mapped, premultiplied, undithered, no cut)
    /// read back; per texel it computes in double
    ///   over   - the rects combined as the multi-rect combine does,
    ///   screen - 1 - prod(1 - A_i),
    ///   ideal  - neonToneMap(sum_i inverse(A_i)).
    /// and prints, over the texels two rects light, how far over and screen are
    /// from ideal in 8-bit levels, and the deepest place over is darker than
    /// ideal. --dump writes over / ideal / screen / diff (x8) PNGs per frame;
    /// --frames sets the number of samples of the rotating scene (4).
    ///
    /// The mode's own gate: the reference is checked first (two coincident
    /// rects summed through it against one rect at twice the intensity,
    /// rendered by the library), and the multi-rect effect's own shared
    /// buffer must equal `over`. The notch numbers themselves are printed,
    /// never judged. Returns non-zero when a gate fails.
    int NotchCheck(int argc, char **argv);
}

#endif

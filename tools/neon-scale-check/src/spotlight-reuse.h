#ifndef _NEON_SCALE_CHECK_SPOTLIGHT_REUSE_H_
#define _NEON_SCALE_CHECK_SPOTLIGHT_REUSE_H_

namespace NeonScaleCheck
{
    /// `neon-scale-check spotlight-reuse [--digest] [--force-8bit] [--dump DIR]`: the
    /// spotlight at its reduced scales, drawn as one scripted sequence and
    /// reported frame by frame.
    ///
    /// The sequence runs a five-lamp rig at 1.0, 0.5, 0.25 and 0.125 and moves
    /// through everything the scaled path depends on: still frames, a lamp
    /// moving, its intensity and tint changing, a viewport change and back, a
    /// lamp clipped (which pins the scale to 1.0) and unclipped, the layer
    /// off and on, a lamp added, and the scale changing between frames.
    ///
    /// --force-8bit refuses RGBA16F through SharedBuffer::SetFormatRefuser, so
    /// every reduced buffer lands on RGBA8 and the blit, not the draw, dithers
    /// (HoldsSubLevels false) - the path a half-float-less driver takes.
    ///
    /// With --digest each frame prints a 64-bit FNV-1a digest of its RGBA
    /// bytes, so the output of two builds can be diffed: the gate for a change
    /// that must not move a pixel (D3 moved the spotlight's buffer onto
    /// ScaledTarget and compared the digests before and after). Without it the
    /// mode prints the frame list, then runs the self-comparing checks (reduced
    /// scales against 1.0, the clip pin, RGBA8 against half float) and returns 1
    /// if any fails. With it, only the digests: returns 0.
    int SpotlightReuseCheck(int argc, char **argv);
}

#endif

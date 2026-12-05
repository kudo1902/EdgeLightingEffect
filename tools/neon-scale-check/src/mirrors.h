#ifndef _NEON_SCALE_CHECK_MIRRORS_H_
#define _NEON_SCALE_CHECK_MIRRORS_H_

namespace NeonScaleCheck
{
    /// `neon-scale-check mirrors [--only SHORTCUT] [--verbose]`: the CPU
    /// mirrors of shader terms, checked against the shader. Each mirror lets
    /// the renderer SKIP work it has proved invisible (GetGlowInnerReach: the
    /// quad's interior hole; GetCornerSkip: a corner arc skipped whole;
    /// IsPerimeterUnread; IsGlowCoverUnread), and each has a bit in
    /// NeonBypass::SHORTCUTS that turns the shortcut off. For a grid of
    /// configs chosen to stress it (at scales 1.0, 0.5 and 0.35), `mirrors`
    /// renders the steady frame with the bit clear and with it set, compares
    /// the frame and the neon's shared buffer, and fails when the shortcut
    /// moved a pixel by more than its bound: 0 levels for PERIMETER_UNREAD, 1
    /// for GLOW_HOLE and CORNER_SKIP (under half a level before rounding),
    /// and a measured one for GLOW_COVER_UNREAD. A last row holds the glow
    /// coverage table's dirty-piece masks (GetGlowCoverPieceSpans) to
    /// NeonBypass::GLOW_COVER, byte for byte, over arcs and segments swept
    /// across corners and piece boundaries. Prints a table; returns the
    /// process exit code.
    int MirrorsCheck(int argc, char **argv);
}

#endif

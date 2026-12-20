#ifndef _NEON_SCALE_CHECK_INSTANCES_H_
#define _NEON_SCALE_CHECK_INSTANCES_H_

namespace NeonScaleCheck
{
    /// `neon-scale-check instances [--variants V] [--frames F] [--bypass MASK]
    /// [--time] [--dither] [--dump DIR] [--verbose]`: the several-rects neon against N separate renderers.
    ///
    /// For 2, 3 and 4 overlapping rects (varied sizes, colours, arcs, segments,
    /// one-sided glows, cutoffs and fills, the opaque ALL on the back rect),
    /// at resolution scales 1.0 and 0.5, still, with every hue rotating and
    /// with every intensity pulsing (so each rect's field settles and bakes),
    /// and with rects switched off and on part-way through, it draws the
    /// frames of ONE effect holding all the rects (rects of NeonConfig::rects) and of N
    /// effects each holding one rect, drawn in turn onto the same target in
    /// z-order. Every frame must be byte-identical. Returns the process exit
    /// code: non-zero on any difference. --bypass sets NeonRenderer::SetBypass
    /// on every effect (0, the renderer as shipped, by default; 0xff is every
    /// skip off): With --time, after the comparison, prints the frame time of N rects as one
    /// effect against N effects drawn in turn, still / hue / intensity, and the
    /// CPU time of the calls. --time-only skips the comparison and prints only the table of --time (the builds interleaved by a script). --memory prints, instead of the comparison, the neon's
    /// live textures (size and format, MEMTEX lines to join to the library's
    /// "Framebuffer[NAME] sized to" log lines by id) and their total for 1-4 rects at 1080p and 4K, scale
    /// 0.5, still and under a rotating hue. --grid N (with --time, --time-only or --memory) swaps the
    /// case layout for 1 to N cards in a grid, N up to MAX_NEON_RECTS. --bypass tells a difference of the skips from one of the rects.
    int InstancesCheck(int argc, char **argv);
}

#endif

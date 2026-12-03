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
    /// CPU time of the calls. --bypass tells a difference of the skips from one of the rects.
    int InstancesCheck(int argc, char **argv);
}

#endif

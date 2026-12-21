#ifndef _NEON_SCALE_CHECK_STATE_CALLS_H_
#define _NEON_SCALE_CHECK_STATE_CALLS_H_

namespace NeonScaleCheck
{
    /// `neon-scale-check state-calls`: how many fixed-function state calls
    /// (and state queries) one still frame and one hue frame make, per scene.
    /// Informational; always returns 0.
    int StateCallsCheck(int argc, char **argv);

    /// `neon-scale-check render-passes`: the target binds, target switches
    /// and draws of one frame at 1, 2 and 4 rects, still and hue, and a
    /// failure if any framebuffer bind falls between two draws of the emission
    /// program (the emission stage is one render pass for every rect, C2a).
    int RenderPassesReport(int argc, char **argv);
}

#endif

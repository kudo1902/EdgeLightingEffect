#include "renderer/neon/neon-tuning.h"
#include "neon/neon-common.glsl"
#include "neon/neon-pieces.glsl"
#include "neon/neon-sdf.glsl"
#include "neon/neon-grade.glsl"
#include "neon/neon-shade.glsl"
// ---------------------------------------------------------------------------
// The neon's shading program, linked twice: pass 1b (at resolutionScale, into the
// reduced buffer) and the edge ring (at full resolution, onto the target). See
// NeonPrograms::EnsureGlowPrograms. The shading is neonShade, in neon-shade.glsl;
// here is what follows the grade: the tone map, the one-sided cut and the cutoffs
// as coverage, the alpha and the dither.
// ---------------------------------------------------------------------------

// Set on pass 1b while several rects' glows are summed: the buffer then holds the
// PRE-tone-map emission, which the resolve pass adds across rects and grades once.
// The clamp below keeps a half-float channel from reaching the infinity that
// tone-maps to NaN.
uniform int uLinearOut;

void main() {
    NeonEdge edge;
    vec3 result = neonShade(false, edge);
    if (uLinearOut != 0) {
        fragColor = vec4(min(result, vec3(NEON_LINEAR_MAX)), 1.0);
        return;
    }
    bool blitOwnsCut = (uBlitOwnsCut != 0);

    // --- Grade --------------------------------------------------------
    result = neonToneMap(result);

    // --- One-sided cut: mask the WHOLE layer at the line --------------
    // Anchored at the opaque fill's own edge and feathered INTO the lit side
    // (sideAA / sideSoft / sideBack in neonShade).
    //
    // BELOW THE GRADE: the cut is COVERAGE. Above the tone map a half-covered
    // filament pixel comes out at 94% rather than 50%, and so does the alpha.
    //
    // `1.0 - smoothstep(lo, hi, d)` and not smoothstep(hi, lo, d): edge0 > edge1 is
    // UNDEFINED in GLSL.
    //
    // THE RING ONLY: neon-blit.frag applies this expression for pass 1b, and
    // neon-ring-field.frag for the ring's field. Keep the three in step.
    if (!blitOwnsCut)
    {
        if (uGlowSide == GLOW_SIDE_INSIDE)       result *= 1.0 - smoothstep(edge.sideBack - edge.sideSoft, edge.sideBack, edge.d);
        else if (uGlowSide == GLOW_SIDE_OUTSIDE) result *= smoothstep(-edge.sideBack, edge.sideSoft - edge.sideBack, edge.d);
    }

    // --- Hard cutoff masks: close the band at its two boundaries ------
    // Inside the band means outside the shrunk rect (dIn >= 0) and inside the grown
    // one (dOut <= 0); each ramp spans its full softness, centred on inMid /
    // outMid. A disabled side's sentinel passes 1.0 through. BELOW THE GRADE, like
    // the cut.
    //
    // THE RING ONLY, like the cut, with the same two copies to keep in step.
    if (!blitOwnsCut)
    {
        result *= smoothstep(-edge.inHalf, edge.inHalf, edge.dIn);
        result *= 1.0 - smoothstep(-edge.outHalf, edge.outHalf, edge.dOut);
    }

    // Premultiplied, so the glow composites over any background. Coverage = the
    // brightest channel: the hot core occludes and reads as a solid tube, the dim
    // halo stays additive, the dark surround leaves the background untouched.
    float alpha = clamp(max(result.r, max(result.g, result.b)), 0.0, 1.0);
    // The output dither, on the ring's write to the caller's framebuffer only:
    // pass 1b writes the reduced buffer, which the blit dithers as it writes.
    fragColor = vec4(blitOwnsCut ? result : neonDither(result), alpha);
}

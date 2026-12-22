// ---------------------------------------------------------------------------
// The opaque fill's coverage of one fragment: how much of the pixel the fill
// paints. Shared by the fill (black-rect.frag) and the batched composites
// (neon-batch.glsl), which take the fill of every rect IN FRONT of a rect off
// that rect's light, as drawing the fill over it did.
//
// Not a shader: it has no main(). Include after neon-sdf.glsl.
// ---------------------------------------------------------------------------

precision highp float;

#define OPAQUE_MODE_NONE    0
#define OPAQUE_MODE_OUTSIDE 1
#define OPAQUE_MODE_INSIDE  2
#define OPAQUE_MODE_BOTH    3
#define OPAQUE_MODE_ALL     4

// @p localPos is the fragment in the rect's own frame, @p d its sdRoundBox
// distance and @p aa its width in px (floored above 0, taken by the caller,
// which owns the derivative). @p cut is the FILL's (inside size, inside
// softness, outside size, outside softness); @p mode an OPAQUE_MODE_*.
float neonFillCoverage(vec2 localPos, float d, float aa, vec2 halfSize, float radius, int mode, vec4 cut) {
    float inHalf  = 0.5 * max(cut.y, aa);
    float outHalf = 0.5 * max(cut.w, aa);

    // WHERE each fade sits: it starts at the cutoff and runs the requested
    // softness beyond it, so its MIDPOINT is softness/2 past the cutoff. The
    // band distances in the arms below are measured from that midpoint and
    // the ramps built symmetrically about it over the floored width - exactly
    // cutoff -> cutoff + softness at or above the aa floor. Below the floor
    // the one-pixel ramp stays centred on the requested fade rather than
    // starting at the cutoff, so a softness-0 edge's 50% point is the cutoff
    // itself - the same rule neon.frag follows, where anchoring the floored
    // ramp at the cutoff would move the edge with resolutionScale. Plain ALU,
    // so it may sit up here with the other widths.
    float inMid  = cut.x  + 0.5 * max(cut.y,  0.0);
    float outMid = cut.z + 0.5 * max(cut.w, 0.0);

    // The d == 0 edge is covered by an EXACT box filter, not a smoothstep.
    //
    // For a straight edge with |grad d| = 1, a pixel whose centre sits at
    // signed distance d is covered by exactly clamp(0.5 - d/aa, 0, 1) - a ramp
    // ONE pixel wide, spanning d in [-aa/2, +aa/2]. smoothstep(-aa, aa, d)
    // spans TWO, so it shaded pixels that are wholly inside the shape.
    //
    // That showed up as "the outermost 1 px is not black" whenever the
    // geometry ends on a pixel boundary - a 1920x1080 rect filling a 1920x1080
    // surface, i.e. the on-device fullscreen case. The outer pixel's centre is
    // at gl_FragCoord 0.5, so d = -0.5: half a pixel inside, hence fully
    // covered, but the doubled ramp returned 1 - smoothstep(-1, 1, -0.5)
    // = 0.844 and let 15.6% of the background through all the way round.
    // OUTSIDE had the mirror bug, tinting that same ring at 0.156 when it
    // should not touch the interior at all.
    //
    // Normally invisible because the neon filament peaks at d = 0 and covers
    // that pixel - DebugConfig::opaqueOnly is what exposes it.
    //
    // Linear, not smoothstep, on purpose: this IS the analytic coverage, and
    // it matches the "pixel-crisp" intent stated above. The cutoff boundaries
    // keep their smoothstep even though they are now the same width, because
    // there the ramp is an artistic feather that can run tens of px wide
    // (the cutoffs' softness), and a linear alpha ramp that wide shows Mach banding
    // at its ends. At the aa floor the two shapes differ by at most ~0.09
    // coverage on the single boundary pixel, which is not resolvable.
    float edgeIn  = clamp(0.5 - d / aa, 0.0, 1.0); // 1 inside the rect, 0 outside
    float edgeOut = 1.0 - edgeIn;                  // mirror, for OUTSIDE

    // The band boundaries are computed INSIDE the arms that read them, not
    // once above the chain. Each arm uses at most one of them - OUTSIDE never
    // looks at the inner boundary, INSIDE never at the outer - so hoisting
    // them made every OUTSIDE and INSIDE fragment pay for a distance it then
    // discarded. bandOuterDistance is the one that matters: at cornerRadius 0
    // it is a whole second sdRoundBox, length() and all, and cornerRadius 0 is
    // not an exotic setting.
    //
    // MEASURED NOTHING, and that is worth writing down so nobody re-measures
    // it hoping otherwise. INSIDE at cornerRadius 0, cutoffs off, fill
    // isolated with debug.opaqueOnly, 3600x2126, min of 200 frames around
    // glFinish, three runs a side: 0.79 / 0.84 / 0.82 ms hoisted against
    // 0.81 / 0.74 / 0.87 ms sunk. That is one distribution, not two - the
    // Apple GLSL compiler was already sinking the pure computation into the
    // arm that consumes it, exactly as a compiler is free to do.
    //
    // Kept anyway, on two grounds and neither of them speed on this driver:
    // the source now says what it means, and this project's real target is a
    // Mali / Tizen compiler nobody here has measured. Also because this
    // shader has already been bitten once by trusting a compiler to do the
    // obvious thing with its control flow - see the 35% note at the top of
    // main(), which is why the guards below are arms rather than early
    // returns. Being explicit is free; assuming was not.
    //
    // Note what did NOT move: `aa`, `inHalf`, `outHalf`, `edgeIn` and
    // `edgeOut` all stay above the chain, because `aa` comes from a derivative.
    // A derivative must not end up downstream of control flow the compiler
    // cannot prove uniform - that IS the 35% mistake documented at the top.
    // Only branch-free ALU moves down here; the derivative stays put.
    float coverage = 0.0;
    if (mode == OPAQUE_MODE_ALL) {
        // Coverage 1 everywhere - none of the shaping above changes it.
        // Reached only when the CPU could not substitute a clear, i.e. with
        // the depth or stencil test enabled (see the mode table at the top of
        // this file), so it is rare rather than dead. See the note at the top
        // of main() for why it is an arm of this chain rather than an early
        // return.
        coverage = 1.0;
    } else if (mode == OPAQUE_MODE_OUTSIDE) {
        // 0 <= d <= outsideCutoff. No inner boundary here.
        float dOut = bandOuterDistance(localPos, d, halfSize, radius, outMid);
        float rise = edgeOut;
        float fall = 1.0 - smoothstep(-outHalf, outHalf, dOut);
        coverage   = rise * fall;
    } else if (mode == OPAQUE_MODE_INSIDE) {
        // -insideCutoff <= d <= 0. No outer boundary here - this is the arm
        // that was paying for a second sdRoundBox it never read.
        float dIn  = bandInnerDistance(d, inMid);
        float rise = smoothstep(-inHalf, inHalf, dIn);
        float fall = edgeIn;
        coverage   = rise * fall;
    } else if (mode == OPAQUE_MODE_BOTH) {
        // -insideCutoff <= d <= +outsideCutoff (the full glow band). The one
        // arm that genuinely needs both boundaries.
        float dIn  = bandInnerDistance(d, inMid);
        float dOut = bandOuterDistance(localPos, d, halfSize, radius, outMid);
        float rise = smoothstep(-inHalf, inHalf, dIn);
        float fall = 1.0 - smoothstep(-outHalf, outHalf, dOut);
        coverage   = rise * fall;
    }
    return coverage;
}

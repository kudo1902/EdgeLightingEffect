// ---------------------------------------------------------------------------
// The opaque fill's coverage of one fragment. Shared by the fill (black-rect.frag)
// and the batched composites (neon-batch.glsl), which take the fill of every rect
// IN FRONT of a rect off that rect's light.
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

    // Each fade's MIDPOINT, softness/2 past the cutoff, with the ramp built
    // symmetrically about it: cutoff -> cutoff + softness at or above the aa floor.
    // Below the floor a softness-0 edge's 50% point is the cutoff itself, as in
    // neon.frag.
    float inMid  = cut.x  + 0.5 * max(cut.y,  0.0);
    float outMid = cut.z + 0.5 * max(cut.w, 0.0);

    // The d == 0 edge is an EXACT box filter: a pixel whose centre is d from a
    // straight edge is covered by clamp(0.5 - d/aa, 0, 1), a ramp ONE pixel wide.
    // smoothstep(-aa, aa, d) spans two and shades pixels wholly inside the shape.
    // The cutoffs keep their smoothstep: a linear ramp tens of px wide shows Mach
    // banding at its ends.
    //
    // Notes: docs/design/source-notes.md, "The fill's edge: an exact box filter".
    float edgeIn  = clamp(0.5 - d / aa, 0.0, 1.0); // 1 inside the rect, 0 outside
    float edgeOut = 1.0 - edgeIn;                  // mirror, for OUTSIDE

    // Each arm computes only the band boundary it reads: at cornerRadius 0
    // bandOuterDistance is a second sdRoundBox. `aa` comes from a derivative and
    // must stay with the caller, above any control flow the compiler cannot prove
    // uniform; the modes are arms of one chain, not early returns, for the same
    // reason (black-rect.frag).
    //
    // Notes: docs/design/source-notes.md, "The band boundaries, inside their arms".
    float coverage = 0.0;
    if (mode == OPAQUE_MODE_ALL) {
        // Coverage 1 everywhere. The fill pass clears instead of drawing this mode.
        coverage = 1.0;
    } else if (mode == OPAQUE_MODE_OUTSIDE) {
        // 0 <= d <= outsideCutoff. No inner boundary here.
        float dOut = bandOuterDistance(localPos, d, halfSize, radius, outMid);
        float rise = edgeOut;
        float fall = 1.0 - smoothstep(-outHalf, outHalf, dOut);
        coverage   = rise * fall;
    } else if (mode == OPAQUE_MODE_INSIDE) {
        // -insideCutoff <= d <= 0. No outer boundary here.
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

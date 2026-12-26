// ---------------------------------------------------------------------------
// The one-sided cut and the inside / outside cutoffs as COVERAGE of one
// fragment, shared by the blit (neon-blit.frag) and the batched composites
// (neon-batch.glsl), so a rect's edge lands on the same pixels whether it is
// drawn alone or summed with other rects.
//
// Not a shader: it has no main(). Include after neon-sdf.glsl and the tuning
// header (CUTOFF_NEUTRALISED).
// ---------------------------------------------------------------------------

precision highp float;

// @p cut is (inside size, inside softness, outside size, outside softness), in
// destination px; @p d and @p aa are p's sdRoundBox distance and its width in
// destination px (floored above 0). glowSide: 0 both, 1 inside, 2 outside.
float neonEdgeCut(vec2 p, float d, float aa, vec2 halfSize, float radius,
                  int glowSide, float sideSoftness, vec4 cut) {
    bool cutIn  = glowSide != 2 && cut.x < 0.5 * CUTOFF_NEUTRALISED;
    bool cutOut = glowSide != 1 && cut.z < 0.5 * CUTOFF_NEUTRALISED;
    float result = 1.0;
    float soft   = max(sideSoftness, aa);
    float back   = 0.5 * aa;

    if (glowSide == 1)
    {
        result = 1.0 - smoothstep(back - soft, back, d);
    }
    else if (glowSide == 2)
    {
        result = smoothstep(-back, soft - back, d);
    }

    if (cutIn || cutOut)
    {
        float inHalf  = 0.5 * max(cut.y, aa);
        float outHalf = 0.5 * max(cut.w, aa);
        float inMid   = cut.x + 0.5 * max(cut.y, 0.0);
        float outMid  = cut.z + 0.5 * max(cut.w, 0.0);
        float dIn     = cutIn  ? d + inMid : CUTOFF_NEUTRALISED;
        float dOut    = cutOut ? bandOuterDistance(p, d, halfSize, radius, outMid)
                               : -CUTOFF_NEUTRALISED;
        result *= smoothstep(-inHalf, inHalf, dIn);
        result *= 1.0 - smoothstep(-outHalf, outHalf, dOut);
    }
    return result;
}

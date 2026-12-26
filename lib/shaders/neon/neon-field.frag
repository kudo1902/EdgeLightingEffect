#include "renderer/neon/neon-tuning.h"
#include "neon/neon-grade.glsl"
#include "neon/neon-sdf.glsl"
#include "neon/neon-field-common.glsl"
// ---------------------------------------------------------------------------
// The hue-invariant field's composite (pass 1c): draws pass 1b's glow quad into the
// reduced buffer, unblended, in pass 1b's place, under a rotating hue or a moving
// intensity (NeonGeometry::IsFieldEligible). The factorisation and the shading
// itself, fieldShade, are in neon-field-common.glsl.
//
// Nothing follows the grade: pass 1b leaves the cut and the cutoffs to the blit.
//
// The texel a fragment wants is floor((vPos - uFieldOrigin) * uFieldTexelScale),
// rect-local, so it does not depend on where the host's viewport starts. The field
// is a window of whole texels of the reduced buffer's grid, and the scale is that
// buffer's texels per scaled px, just under 1.
// ---------------------------------------------------------------------------

uniform vec2      uFieldOrigin; ///< vPos of the field's texel (0, 0) corner.
uniform vec2      uFieldTexelScale; ///< Field texels per vPos unit: the reduced buffer's texels per scaled px.
uniform float     uResolutionScale; ///< The reduced buffer's scale: converts its px to destination px, as neon.frag does.
uniform int       uLinearOut;       ///< As neon.frag's: write the pre-tone-map emission.

void main() {
    // Pass 1b's discards, term for term (uBlitOwnsCut 1): the cull
    // BLIT_SIDE_GUARD_PX past the one-sided cut and BLIT_CUTOFF_GUARD_PX past each
    // cutoff's ramp. Without them the shared buffer carries a line of glow past the
    // edge where pass 1b leaves 0.
    //
    // The ONLY culls the field's pixels get: this draws pass 1b's quad through pass
    // 1b's projection, so it decides as pass 1b does, to the bit. The bake, on a
    // grid of its own, does not, and must not cull. The derivative sits above every
    // discard.
    {
        vec2  halfSize = uRectSize * 0.5;
        float d        = sdRoundBox(vPos, halfSize, uCornerRadius);
        float sideAA   = max(sdRoundBoxFwidth(vPos, halfSize, uCornerRadius) * uResolutionScale, 1e-6);
        if (uGlowSide == GLOW_SIDE_INSIDE  && d >  BLIT_SIDE_GUARD_PX) discard;
        if (uGlowSide == GLOW_SIDE_OUTSIDE && d < -BLIT_SIDE_GUARD_PX) discard;
        float inHalf  = 0.5 * max(uInsideCutoffSoftness,  sideAA);
        float outHalf = 0.5 * max(uOutsideCutoffSoftness, sideAA);
        float inMid   = uInsideCutoff  + 0.5 * max(uInsideCutoffSoftness,  0.0);
        float outMid  = uOutsideCutoff + 0.5 * max(uOutsideCutoffSoftness, 0.0);
        float dOut = (uGlowSide == GLOW_SIDE_INSIDE)
                         ? -CUTOFF_NEUTRALISED
                         : bandOuterDistance(vPos, d, halfSize, uCornerRadius, outMid);
        float dIn  = (uGlowSide == GLOW_SIDE_OUTSIDE) ? CUTOFF_NEUTRALISED : bandInnerDistance(d, inMid);
        if (dOut >  outHalf + BLIT_CUTOFF_GUARD_PX ) discard;
        if (dIn  < -(inHalf + BLIT_CUTOFF_GUARD_PX)) discard;
    }
    vec2 field = texelFetch(uField, ivec2(floor((vPos - uFieldOrigin) * uFieldTexelScale)), 0).rg;
    if (uLinearOut != 0) {
        fragColor = vec4(min(fieldLinear(field), vec3(NEON_LINEAR_MAX)), 1.0);
        return;
    }
    vec3 result = fieldShade(field);

    // Not dithered: this writes the reduced buffer, which the blit reads
    // filtered and dithers itself.
    float alpha = clamp(max(result.r, max(result.g, result.b)), 0.0, 1.0);
    fragColor = vec4(result, alpha);
}

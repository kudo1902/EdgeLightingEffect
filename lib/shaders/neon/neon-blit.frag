#include "renderer/neon/neon-tuning.h"
#include "neon/neon-grade.glsl"
#include "neon/neon-sdf.glsl"
#include "neon/neon-edge-cut.glsl"
precision highp float;

// Pass 2b: the bilinear composite of the neon's reduced buffer (premultiplied
// colour + coverage alpha) onto the caller's framebuffer, over the part of the
// frame outside the edge ring - and only where the glow can still be non-zero.
// NeonInputs::SetupRingGeometry builds both areas.
//
// THE ONE-SIDED CUT AND THE CUTOFFS ARE APPLIED HERE, not in neon.frag. A cut made
// in the reduced buffer is made in the wrong units: each destination pixel is
// rebuilt from the 2x2 buffer texels round it, so light washes 1/scale pixels over
// the line and the feather loses its bottom range. This pass is full-res, so its
// pixel width (sdRoundBoxFwidth) is one DESTINATION pixel.
//
// neon.frag culls BLIT_SIDE_GUARD_PX past the cut and BLIT_CUTOFF_GUARD_PX past
// each cutoff's ramp, leaving a lit guard band for the filter to rebuild the
// boundary from; the hard step where that cull bites is inside what this masks.
//
// Notes: docs/design/source-notes.md, "Why the blit applies the cut and the
// cutoffs".

// The neon's alone: the spotlight and the flare have blits of their own.
//
// The ordinals of EdgeLighting::GlowSide, cast straight to an int on the CPU:
// renumber the enum and these follow.
#define GLOW_SIDE_BOTH    0
#define GLOW_SIDE_INSIDE  1
#define GLOW_SIDE_OUTSIDE 2

in vec2 vPos;
out vec4 fragColor;

uniform sampler2D uSource;

// vPos -> uSource UV. vPos is rect-local full-res px, not NDC: the CPU uploads the
// reduced buffer's region map, 1 / region.size and -region.origin / region.size
// (GetBufferRegion).
uniform vec2 uUVScale;
uniform vec2 uUVOffset;

// Geometry of the cut, all in FULL-RES px: this pass is never scaled.
uniform vec2  uRectSize;
uniform float uCornerRadius;
uniform vec2  uRectCenter;
uniform int   uGlowSide;
uniform float uGlowSideSoftness; // NOT pre-multiplied by the resolution scale.

// The cutoffs, in FULL-RES px: the values neon.frag receives, without the scale. A
// disabled side arrives as a huge sentinel (CUTOFF_NEUTRALISED in neon-tuning.h).
uniform float uInsideCutoff;
uniform float uInsideCutoffSoftness;
uniform float uOutsideCutoff;
uniform float uOutsideCutoffSoftness;

// sdRoundBox and bandOuterDistance are neon.frag's own, from neon-sdf.glsl.

void main() {
    vec2 uv = vPos * uUVScale + uUVOffset; // rect-local full-res px -> buffer UV
    vec4 src = texture(uSource, uv); // premultiplied colour + coverage alpha

    // GlowSide::BOTH with no cutoff, the default, pays only the texture read. The
    // derivative inside the branch is safe BECAUSE the condition is uniform; it
    // must never sit under control flow that varies between fragments. Re-measure
    // BOTH as well as a one-sided scene if this block is restructured.
    //
    // A cutoff is live when it is enabled AND glowSide does not already cull its
    // side; neon.frag neutralises exactly that side.
    //
    // Notes: docs/design/source-notes.md, "The blit's one branch".
    bool cutIn  = uGlowSide != GLOW_SIDE_OUTSIDE && uInsideCutoff  < 0.5 * CUTOFF_NEUTRALISED;
    bool cutOut = uGlowSide != GLOW_SIDE_INSIDE  && uOutsideCutoff < 0.5 * CUTOFF_NEUTRALISED;
    float cut = 1.0;
    if (uGlowSide != GLOW_SIDE_BOTH || cutIn || cutOut)
    {
        vec2  p        = gl_FragCoord.xy - uViewportOrigin - uRectCenter;
        vec2  halfSize = uRectSize * 0.5;
        float d        = sdRoundBox(p, halfSize, uCornerRadius);
        float aa       = max(sdRoundBoxFwidth(p, halfSize, uCornerRadius), 1e-6);
        cut = neonEdgeCut(p, d, aa, halfSize, uCornerRadius, uGlowSide, uGlowSideSoftness,
                          vec4(uInsideCutoff, uInsideCutoffSoftness, uOutsideCutoff, uOutsideCutoffSoftness));
    }

    fragColor = src * cut;

    // This is the write to the caller's framebuffer, so where the half-float buffer
    // meets 8 bits: the dither goes here.
    fragColor.rgb = neonDither(fragColor.rgb);
}

#include "renderer/neon/neon-tuning.h"
precision highp float;

// ---------------------------------------------------------------------------
// Perimeter emission pre-pass (pass 0a).
//
// Bakes the FRAGMENT-INVARIANT half of the gather loop (neon-gather.frag) into a
// small texture, NEON_MAX_LOOP_SAMPLES wide and 2 tall: the arc winner-take-all,
// the segment bells and the LUT fetches are pure functions of (si, uHuePhase,
// config), si = i / N, so they are computed once per sample here instead of once
// per sample per fragment.
//
// Two rows because the gather keeps two independently normalised sums:
//
//     col       = SUM(baseColI * arcW * g) / SUM(arcW * g)      <- arc hue
//     segColHue = SUM(segColour * bell * g) / SUM(bell * g)     <- segment hue
//
// Each needs its own numerator AND its own denominator:
//
//   row 0 (y = 0):  .rgb = baseColI * arcW      .a = arcW
//   row 1 (y = 1):  .rgb = SUM(segColour*bell)  .a = SUM(bell)
//
// uIntensity is NOT folded in: it cancels out of the normalisation, and reaches the
// emission through neon.frag's pointwise coverages. Both rows can exceed 1.0
// (boosts stack, and an arc's intensity is unbounded), so the target wants a float
// format; RGBA8 is the fallback.
//
// NOT baked here: anything that reads the FRAGMENT's own perimeter position - the
// pointwise coverages, the filament gate, the stop alpha. At sample resolution they
// would step. See docs/design/emission-prepass.md.
// ---------------------------------------------------------------------------

out vec4 fragColor;

/// The hue's phase: hueRotationRate integrated over the clock's time on the CPU, in
/// double (PhaseAccumulator). Time reaches this pass in no other form.
uniform float uHuePhase;
uniform int   uNumSamples; ///< Samples in use; 1..NEON_MAX_LOOP_SAMPLES. Texels past it are written but never read.
/// First row of this rect's slice of the emission atlas (two rows a rect, drawn
/// through a viewport that clips to them): gl_FragCoord.y is in the ATLAS.
uniform int   uSliceRow;

// The LUT atlases, read here rather than re-derived on the CPU, which would have to
// reproduce bilinear REPEAT filtering.
uniform sampler2D uGradientLUT;
uniform sampler2D uSegmentLUT;
uniform sampler2D uArcLUT;

layout(std140) uniform SegmentBlock
{
    int  uSegmentCount;
    vec4 uSegments[MAX_SEGMENT_BOOSTS];
};

layout(std140) uniform ArcBlock
{
    int  uArcCount;
    vec4 uArcs[MAX_ARCS];
};

// The feather widths set the hue blend where two arcs meet: changing them changes
// the ring's colour hand-over.
float arcInside(float si, float start, float length, float invNumSamples) {
    if (length >= 1.0 - 1e-6) return 1.0;   // full coverage
    if (length <= 1e-6)       return 0.0;   // empty
    float fHead = invNumSamples;
    float fTail = 0.25 * invNumSamples;
    // Into [0, 1): the two tests below reach one lap ahead and no further.
    start -= floor(start);
    float end = start + length;
    float g1a = smoothstep(start - fTail, start, si);
    float g2a = 1.0 - smoothstep(end, end + fHead, si);
    float g1b = smoothstep(start - fTail, start, si + 1.0);
    float g2b = 1.0 - smoothstep(end, end + fHead, si + 1.0);
    return max(g1a * g2a, g1b * g2b);
}

void main() {
    // gl_FragCoord.x is the sample index, .y picks the row. si is computed
    // directly, not accumulated, so it carries no drift.
    float invNumSamples = 1.0 / float(max(uNumSamples, 1));
    float si = floor(gl_FragCoord.x) * invNumSamples;
    float ti = si - uHuePhase;

    // --- Arc winner-take-all -----------------------------------------------
    float bestMask = 0.0;
    int   bestIdx  = -1;
    for (int a = 0; a < uArcCount; a++) {
        vec4  arc  = uArcs[a];
        float mask = arcInside(si, arc.x, arc.y, invNumSamples) * arc.z;
        if (mask > bestMask) {
            bestMask = mask;
            bestIdx  = a;
        }
    }
    float arcW = bestMask;

    // Winner's colour: arc-local with stops of its own, perimeter space otherwise.
    // segFallback is what a stop-less segment inherits: the arc's colour where an
    // arc covers, the base gradient where none does.
    vec3 baseColI;
    vec3 segFallback;
    if (bestIdx >= 0) {
        vec4 winner = uArcs[bestIdx];
        // .w is a bitmask (bit 0 = hasStops; the bits above are the abutments,
        // used only by the coverage feather) - test bit 0, not the whole value.
        if (mod(winner.w, 2.0) >= 0.5) {
            // NO hue term: uArc is the arc's own head-to-tail coordinate. WRAPPED,
            // since an arc may straddle the seam. filamentCover's alpha read
            // (neon-shade.glsl) must use the same expression, or colour and alpha
            // come from different texels of the row.
            float rowY = (float(bestIdx) + 0.5) / float(MAX_ARCS);
            float rel  = si - winner.x;
            rel       -= floor(rel);                          // wrap to [0, 1)
            if (rel > 0.5 * (1.0 + winner.y)) { rel -= 1.0; } // behind the start, not past the head
            float uArc = rel / max(winner.y, 1e-4);
            // textureLod, not texture: non-uniform control flow, where an implicit
            // derivative is undefined. The LUTs have no mips.
            baseColI   = textureLod(uArcLUT, vec2(uArc, rowY), 0.0).rgb;
        } else {
            baseColI = textureLod(uGradientLUT, vec2(ti, 0.5), 0.0).rgb;
        }
        segFallback = baseColI;
    } else {
        baseColI    = vec3(0.0);
        segFallback = textureLod(uGradientLUT, vec2(ti, 0.5), 0.0).rgb;
    }

    // --- Row 0: the arc term, premultiplied by its own gather weight -------
    if (gl_FragCoord.y - float(uSliceRow) < 1.0) {
        fragColor = vec4(baseColI * arcW, arcW);
        return;
    }

    // --- Row 1: the segment term -------------------------------------------
    // Summed over the segments, so the gather reads one vec4 per sample however
    // many there are.
    vec3  segSum  = vec3(0.0);
    float bellSum = 0.0;
    for (int s = 0; s < uSegmentCount; s++) {
        vec4  seg  = uSegments[s];
        float rel  = si - seg.x;
        rel       -= floor(rel + 0.5);              // wrap to [-0.5, 0.5]
        float e    = rel * seg.y;                   // normalise by invSigma
        float bell = seg.z * exp(-e * e);           // boost * gaussian
        if (bell < 0.005) continue;                 // too faint to light the sample

        vec3 segColor;
        if (seg.w > 0.5) {
            float tLocal = clamp(0.5 + e * 0.5, 0.0, 1.0);
            float rowY   = (float(s) + 0.5) / float(MAX_SEGMENT_BOOSTS);
            segColor     = textureLod(uSegmentLUT, vec2(tLocal, rowY), 0.0).rgb;
        } else {
            segColor = segFallback;
        }
        segSum  += segColor * bell;
        bellSum += bell;
    }
    fragColor = vec4(segSum, bellSum);
}

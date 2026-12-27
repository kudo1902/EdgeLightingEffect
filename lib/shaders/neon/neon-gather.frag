#include "renderer/neon/neon-tuning.h"
#include "neon/neon-common.glsl"
// ---------------------------------------------------------------------------
// The gather pass (pass 1a)
// ---------------------------------------------------------------------------
//
// The perimeter gather, run ONCE into the gather buffer at its own coarse scale
// (NeonGeometry::GetGatherScale). neon.frag shades everything else from what this
// writes: pass 1b at resolutionScale and the edge ring at full resolution. See
// docs/design/neon-resolution-scale-plan.md section 13.
//
// NO CULLS, unlike neon.frag: passes at OTHER resolutions read these texels, with
// culls at their own guard distances, and a texel culled here would hand their
// bilinear read a black hue just inside a boundary they still draw. So the gather
// runs over its whole quad (NeonInputs::SetupRingGeometry).

// --- The gather loop and everything it reads ---------------------------

// The perimeter sample positions, one vec4 each (only .xy is read), at a fixed
// size: NEON_MAX_LOOP_SAMPLES.
layout(std140) uniform LoopSamplesBlock
{
    vec4 uLoopSamples[NEON_MAX_LOOP_SAMPLES];
};

// How many of the block's entries are in use, from NeonRectConfig::numSamples
// (clamped to 1..NEON_MAX_LOOP_SAMPLES on the CPU).
//
// The emission pre-pass is handed the SAME count: texel i there is sample i here,
// and the two must agree.
uniform int uNumSamples;

// Perimeter emission table from neon-emission.frag:
//   row 0: .rgb = arcColour * arcW, .a = arcW
//   row 1: .rgb = SUM(segColour * bell), .a = SUM(bell)
// Read with texelFetch, never filtered: neighbouring texels are unrelated
// samples. See docs/design/emission-prepass.md.
uniform sampler2D uEmission;
/// First row of this rect's slice of the emission atlas: row 0 of its table is
/// here, row 1 the next (neon-emission.frag's uSliceRow).
uniform int uEmissionRow;

// The gather's four results, all smooth across the screen, which is what lets them
// be stored on a grid far coarser than a pixel.
struct PerimeterGather
{
    vec3  hue;      // base perimeter hue, unit magnitude
    float arcCover; // g-weighted mean arc coverage x intensity
    vec3  segHue;   // segment hue, unit magnitude
    float segCover; // g-weighted mean segment boost x bell
};

// --- Colour gather ---------------------------------------------------------
// Gathers COLOUR and the two mean coverages; the halo and bloom are neon.frag's
// closed forms. Per sample: one UBO read, the distance, and two texelFetches (one
// without segments). Anything that is a pure function of (si, uHuePhase, config)
// belongs in neon-emission.frag, not in this loop.
PerimeterGather gatherPerimeter(vec2 p) {
    // The COLOUR gather weight, and the one length in the neon that is NOT in
    // pixels. The colours are indexed by perimeter FRACTION, so a px-sized kernel
    // would show the same stops washed out on a small rect and crisp on a large
    // one. As a fraction of the perimeter it is also a constant number of
    // sample spacings, 1.13 at NEON_MAX_LOOP_SAMPLES, which keeps it from beading. See docs/design/tuning-notes.md, "Colour
    // kernel".
    float kc  = max(rectPerimeter() * COLOR_BLEND_PERIM_FRAC, EMISSION_MIN_WIDTH);
    float kc2 = kc * kc;

    vec3  acc       = vec3(0.0); // base colour x arc-gated gather weight
    vec3  segAcc    = vec3(0.0); // segment colour x bell x gather weight
    float wsumLit   = 0.0; // SUM ARC-GATED g     - normalises `hue` (see below)
    float wsumSegW  = 0.0; // SUM SEGMENT bell*g  - normalises the segment hue
    // Sum of the UNGATED g: wsumLit / wsumAll and wsumSegW / wsumAll are the
    // g-weighted means of the two coverages, which scale the glow. See neon.frag's
    // glow-coverage block.
    float wsumAll   = 0.0;

    // In a local because some drivers re-read a uniform in the condition per
    // iteration. Never past the end: the block is always NEON_MAX_LOOP_SAMPLES
    // long.
    int n = uNumSamples;

    // TWO LOOP BODIES, ONE UNIFORM BRANCH, and the duplication is deliberate.
    // Without segments the table's row 1 is exactly 0, so the second body drops
    // that fetch and its two accumulations and nothing else. The branch has to be
    // OUTSIDE the loop: per iteration it costs what the fetch it skips costs.
    // One body for both is slower, on the coarse grid too.
    //
    // Notes: docs/design/source-notes.md, "Two loop bodies, one uniform branch".
    if (uSegmentCount > 0) {
        for (int i = 0; i < n; i++) {
            vec2  dv  = p - uLoopSamples[i].xy;
            float dd  = dot(dv, dv);

            float g   = 1.0 / (dd + kc2);

            // Row 0 carries the arc term premultiplied by its own gather weight
            // arcW, plus arcW for the denominator; row 1 the same for the summed
            // segment term.
            vec4 e0 = texelFetch(uEmission, ivec2(i, uEmissionRow), 0);
            vec4 e1 = texelFetch(uEmission, ivec2(i, uEmissionRow + 1), 0);

            // GATED normalisation, and it is the point: dividing by the weight the
            // numerator was gathered with makes `hue` a pure hue of unit magnitude,
            // with no coverage or per-arc intensity in it. Those reach the emission
            // through neon.frag's coverages alone. An ungated divisor drags the lit
            // colour toward black by the unlit far side of the ring, more on a
            // small rect.
            acc      += e0.rgb * g;
            wsumLit  += e0.a   * g;

            // The raw proximity weight g, NOT the arc-gated one, so a segment
            // lights even where no arc covers.
            segAcc   += e1.rgb * g;
            wsumSegW += e1.a   * g;

            wsumAll  += g;
        }
    } else {
        // No segments: row 1 is all zeros, so the fetch and the two adds it
        // feeds are dropped. Everything else is the body above, line for line.
        for (int i = 0; i < n; i++) {
            vec2  dv  = p - uLoopSamples[i].xy;
            float dd  = dot(dv, dv);

            float g   = 1.0 / (dd + kc2);

            vec4 e0 = texelFetch(uEmission, ivec2(i, uEmissionRow), 0);

            acc      += e0.rgb * g;
            wsumLit  += e0.a   * g;
            wsumAll  += g;
        }
    }

    PerimeterGather result;
    // Both are pure hues of unit magnitude; neon.frag attaches the
    // magnitudes from the pointwise coverages.
    result.hue    = acc    / max(wsumLit,  WSUM_EPSILON);
    result.segHue = segAcc / max(wsumSegW, WSUM_EPSILON);

    // The glow's two coverages, SUM(cover * g) / SUM(g).
    //
    // Two divides rather than one reciprocal and two multiplies: a fully lit ring
    // rests on wsumLit / wsumAll being exactly 1.0 when the two sums are equal, and
    // x * (1.0 / x) is not.
    float wsumDen   = max(wsumAll, WSUM_EPSILON);
    result.arcCover = wsumLit  / wsumDen; // arc coverage x intensity
    result.segCover = wsumSegW / wsumDen; // segment boost x bell
    return result;
}

// Both outputs get an explicit location because GLSL ES 3.0 requires that once
// there is more than one.
layout(location = 0) out vec4 oGather;
layout(location = 1) out vec4 oGatherSeg;

void main() {
    PerimeterGather gather = gatherPerimeter(vPos);

    // THE GATHER BUFFER is RGBA16F, or RGBA8 where the driver refuses it, so each
    // value has to fit [0, 1]. The hues do, and are clamped only for a stop
    // authored above 1. The coverages are unbounded, so they are stored as c / (1 +
    // c); neon.frag's gather read decodes them, and the two change together.
    //
    // Location 1 lands only when there are segments; without the attachment GL
    // drops the write.
    oGather    = vec4(clamp(gather.hue,    0.0, 1.0), gather.arcCover / (1.0 + gather.arcCover));
    oGatherSeg = vec4(clamp(gather.segHue, 0.0, 1.0), gather.segCover / (1.0 + gather.segCover));
}

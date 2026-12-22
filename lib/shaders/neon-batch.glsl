// ---------------------------------------------------------------------------
// What the batched composites of the neon share: the per-rect block, the
// linear windows, the masks and the pixel predicates that split one frame
// between the one blit and each rect's edge ring.
//
// Not a shader: it has no main(). neon-batch-blit.frag, neon-batch-ring.frag
// and neon-batch-ring-field.frag include it, after neon-grade.glsl and
// neon-sdf.glsl, and take the pixel position and the derivative in their own
// main() (every function here is derivative-free, so a predicate may discard
// before it).
//
// With two or more rects drawing, each rect's reduced buffer holds its
// PRE-tone-map emission E_k. Unmasked, a pixel is tonemap(sum E_k). Each
// rect's mask m_k (its one-sided cut and cutoffs, and the opaque fills of the
// rects in front of it) is applied by
//
//     out = tonemap(sum m_k E_k) * sum m_k t(e_k) / sum t(m_k e_k)
//
// with e_k the peak of E_k and t the tone map of a peak. A rect alone at a
// pixel is then exactly m * tonemap(E), the mask below the grade as ever; a
// rect fully cut (m_k = 0) leaves the tone map altogether, so the others show
// the tone map of their own sum - weighting tonemap(sum E) by the rects'
// shares instead drew a black notch there, the cut rect's uncut light
// dividing everyone else's; and with every mask 1 it is tonemap(sum E).
//
// THE PARTITION. Every test below compares the pixel position, in the
// effect's frame (gl_FragCoord less the viewport origin, exact half
// integers), with floats uploaded once for every program, half open
// ([lo, hi)), so the blit and every ring decide the same way: a pixel inside
// some rect's ring is that rect's, the LOWEST such index's; otherwise the
// blit's, if it is inside some rect's lit band. So each pixel is drawn once.
// `neon-scale-check partition` counts the draws per pixel.
// ---------------------------------------------------------------------------

#include "neon-edge-cut.glsl"
#include "neon-fill-coverage.glsl"
precision highp float;

/// A full-resolution position's screen derivative, which every composite's
/// position has by construction. A constant and not fwidth: Apple's compiler
/// sinks a derivative past a discard that precedes its use, and at a ring's
/// corner pixel it then read 4 px or more, softening the cut to 0.6 there.
const vec2 BATCH_PX = vec2(1.0);

/// One rect, in the effect's frame (px, y up). The C++ twin is
/// NeonBatchRect in renderer/neon-batch-block.h.
struct BatchRect
{
    vec4 centerHalf; ///< Centre .xy, half size .zw.
    vec4 shape;      ///< Corner radius, glowSide, glowSideSoftness, opaqueMode.
    vec4 cut;        ///< The glow's inside size, softness, outside size, softness.
    vec4 fillCut;    ///< The opaque fill's, the same way.
    vec4 uvMap;      ///< (p - centre) * .xy + .zw: this rect's window uv.
    vec4 bandOuter;  ///< Lit band, lo .xy and hi .zw.
    vec4 bandHole;   ///< Its hole.
    vec4 ringOuter;  ///< Edge ring's box.
    vec4 ringHole;   ///< Its hole.
};

layout(std140) uniform BatchBlock
{
    vec4      uBatchInfo; ///< .x: rects in the block, back to front.
    BatchRect uBatch[NEON_BATCH_RECTS];
};

uniform sampler2D uWindow0;
uniform sampler2D uWindow1;
uniform sampler2D uWindow2;
uniform sampler2D uWindow3;

bool batchInBox(vec2 p, vec4 box) {
    return p.x >= box.x && p.y >= box.y && p.x < box.z && p.y < box.w;
}
bool batchInRing(int k, vec2 p) {
    return batchInBox(p, uBatch[k].ringOuter) && !batchInBox(p, uBatch[k].ringHole);
}
bool batchInBand(int k, vec2 p) {
    return batchInBox(p, uBatch[k].bandOuter) && !batchInBox(p, uBatch[k].bandHole);
}

/// Rect @p k's linear emission at @p p, from its reduced window; 0 outside
/// the window. Separate samplers, chosen by the index: a sampler array is not
/// available on every target.
vec3 batchWindow(int k, vec2 p) {
    vec2 uv = (p - uBatch[k].centerHalf.xy) * uBatch[k].uvMap.xy + uBatch[k].uvMap.zw;
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) {
        return vec3(0.0);
    }
    if (k == 0) {
        return textureLod(uWindow0, uv, 0.0).rgb;
    }
    if (k == 1) {
        return textureLod(uWindow1, uv, 0.0).rgb;
    }
    if (k == 2) {
        return textureLod(uWindow2, uv, 0.0).rgb;
    }
    return textureLod(uWindow3, uv, 0.0).rgb;
}

/// Rect @p k's glow cut and cutoffs at @p p, in its own frame @p local;
/// @p px is the pixel's size in that frame (fwidth, taken by the caller).
float batchCut(int k, vec2 local) {
    vec2  halfSize = uBatch[k].centerHalf.zw;
    float radius   = uBatch[k].shape.x;
    int   side     = int(uBatch[k].shape.y);
    if (side == 0 && uBatch[k].cut.x >= 0.5 * CUTOFF_NEUTRALISED && uBatch[k].cut.z >= 0.5 * CUTOFF_NEUTRALISED) {
        return 1.0; // nothing to cut: spare the distance
    }
    float d        = sdRoundBox(local, halfSize, radius);
    float aa       = max(sdRoundBoxWidth(local, halfSize, radius, BATCH_PX), 1e-6);
    return neonEdgeCut(local, d, aa, halfSize, radius, side, uBatch[k].shape.z, uBatch[k].cut);
}

/// What the opaque fills of the rects in front of rect @p k leave of its
/// light at @p p: the fills are drawn under the whole glow, so a fill that
/// used to be drawn over a rect behind it is taken off that rect's mask here.
float batchFills(int k, vec2 p) {
    float kept = 1.0;
    int   count = int(uBatchInfo.x);
    for (int j = k + 1; j < count; ++j) {
        int mode = int(uBatch[j].shape.w);
        if (mode == OPAQUE_MODE_NONE) {
            continue;
        }
        vec2  local    = p - uBatch[j].centerHalf.xy;
        vec2  halfSize = uBatch[j].centerHalf.zw;
        float radius   = uBatch[j].shape.x;
        float d        = sdRoundBox(local, halfSize, radius);
        float aa       = max(sdRoundBoxWidth(local, halfSize, radius, BATCH_PX), 1e-6);
        kept *= 1.0 - neonFillCoverage(local, d, aa, halfSize, radius, mode, uBatch[j].fillCut);
    }
    return kept;
}

float batchPeak(vec3 c) {
    return max(c.r, max(c.g, c.b));
}

/// What a pixel has gathered of the rects' light, for batchShade.
struct BatchSum
{
    vec3  light; ///< sum m E
    float num;   ///< sum m t(e)
    float den;   ///< sum t(m e)
};

/// The tone map of a peak channel: neonToneMap's own factor.
float batchTone(float peak) {
    return pow(peak / (peak + TONE_MAP_SHOULDER), GAMMA_EXPONENT);
}

/// One rect's linear light @p light under its mask @p mask. A rect masked out
/// or unlit adds nothing at all.
void batchAdd(inout BatchSum sum, vec3 light, float mask) {
    float e = batchPeak(light);
    if (e * mask <= 0.0) {
        return;
    }
    float t = batchTone(e);
    sum.light += mask * light;
    sum.num   += mask * t;
    sum.den   += mask < 1.0 ? batchTone(mask * e) : t;
}

/// Every rect but @p self from its window, at @p p. Only a rect whose lit band
/// holds the pixel is sampled and masked, so the cost follows the overlap and
/// not the number of rects.
void batchAddWindows(inout BatchSum sum, vec2 p, int self) {
    int count = int(uBatchInfo.x);
    for (int k = 0; k < count; ++k) {
        if (k == self || !batchInBand(k, p)) {
            continue;
        }
        vec3 window = batchWindow(k, p);
        if (batchPeak(window) <= 0.0) {
            continue;
        }
        batchAdd(sum, window, batchCut(k, p - uBatch[k].centerHalf.xy) * batchFills(k, p));
    }
}

/// The formula above. Premultiplied, undithered.
vec4 batchShade(BatchSum sum) {
    if (sum.den <= 0.0) {
        return vec4(0.0);
    }
    vec3 result = neonToneMap(min(sum.light, vec3(NEON_LINEAR_MAX))) * (sum.num / sum.den);
    return vec4(result, clamp(batchPeak(result), 0.0, 1.0));
}

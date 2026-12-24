// ---------------------------------------------------------------------------
// What neon.frag and neon-gather.frag share
// ---------------------------------------------------------------------------
//
// Not a shader on its own. neon.frag and neon-gather.frag
// #include it (lib/shaders/generate-shaders.cmake pastes it in at build time),
// after the version line and the tuning header and ahead of the file's own
// source - so everything here is declared before either file's
// first line, and neither declares any of it again.
//
// It is what the gather pass and the shading that reads it back both declare:
// the fragment position, the rect's shape, the segment block and the
// perimeter's length. The gather loop itself is neon-gather.frag's alone -
// it used to live here too, compiled out of neon.frag's reading variant, while
// neon.frag could also run it inline at 1.0; that path is gone
// (docs/design/neon-shader-cleanup-plan.md step 3).

precision highp float;

in vec2 vPos;

// The per-RECT values of the shading, in one std140 block (the C++ twin is
// NeonRectData in renderer/neon/neon-rect-block.h, and `neon-scale-check uniforms`
// holds the two to the same offsets: change the member order in one and the
// other fails). What differs per PASS rather than per rect - uMVP,
// uResolutionScale, uBlitOwnsCut - stays a plain uniform. The gather program
// declares the block too, but only reads rectSize and cornerRadius; the rest
// of its upload is zero.
struct NeonRect
{
    vec2  rectSize;
    float cornerRadius;
    float lineWidth;
    float filamentFalloff; ///< Generalized-Gaussian exponent (N = value * 2); 1.0 = pure Gaussian, lower = smoother (Laplace-like), higher = flatter top.
    float intensity;
    float huePhase;        ///< hueRotationRate integrated over the clock, in double on the CPU (PhaseAccumulator).
    float glowRadius;
    float bloomStrength;
    int   glowSide;
    float glowSideSoftness;
    float insideCutoff;          ///< Cutoff::size of the inside cutoff: positive px distance INSIDE the rect edge where its fade STARTS. Disabled sides collapse to a huge sentinel CPU-side so this branch no-ops.
    float insideCutoffSoftness;  ///< Feather width in px, running on from insideCutoff toward the centre.
    float outsideCutoff;         ///< Cutoff::size of the outside cutoff: positive px distance OUTSIDE the rect edge where its fade STARTS. Disabled sides collapse to a huge sentinel CPU-side.
    float outsideCutoffSoftness; ///< Feather width in px, running on from outsideCutoff away from the rect.
    int   winding;               ///< 0 = CLOCKWISE, 1 = COUNTER_CLOCKWISE (matches Winding enum).
    // Non-zero when nothing below reads the fragment's perimeter position: no
    // segments, every lit arc over the whole ring with no stops of its own, and
    // a gradient ring whose alpha is 255 at every texel. Then the filament's
    // walk over the outline's pieces and the gradient's alpha read are skipped
    // - the nearest-point map that walk replaced was ~9% of a default frame on
    // its own - and the alpha is the 1.0 the read would have returned. Set by
    // the CPU (IsPerimeterUnread), which tests the arcs' length a hair more
    // strictly than arcCoverContinuous does, so it can never claim this where
    // a read would happen.
    int   perimeterUnread;
    // Non-zero on a ring lit uniformly - one arc over the whole ring, no
    // segments - where every piece's own coverage IS the gathered one and the
    // per-piece glow fix adds nothing (uniformCover in neonShade). Set by the
    // CPU from IsGlowCoverUnread, the same test that skips baking the coverage
    // table, so the two can never disagree about whether the table is current.
    int   uniformCover;
    // Distance (in pixels, from the rect edge) to the draw quad's edge. The
    // whole emission is faded to zero just before this, so the bloom never
    // shows a hard rectangular cutoff where the quad clips it - independent of
    // bloom strength.
    float quadMargin;
    // Distance (in pixels, from a corner arc's circle, outward) past which that
    // arc's halo and bloom are skipped: provably under a quarter of half an
    // 8-bit level each. See addCornerPiece and NeonRenderer::GetCornerSkip.
    float cornerSkip;
    // The glow coverage table's layout - its width, its overhangs, the columns
    // its bands share - as it was baked (neon-pieces.glsl,
    // NeonRenderer::GlowCoverLayout).
    vec4  glowCoverLayout;
    // How each band of that table shares its columns between its straight and
    // its corner - the same numbers the bake was given. See glowCoverInner.
    vec2  glowCoverSplit;
};

layout(std140) uniform RectBlock
{
    NeonRect uRects[NEON_RECT_SLOTS];
};

// THE ONE ACCESSOR. Every read of a per-rect value goes through NEON_RECT, so
// the batched pass changes this slot (and these defines) and nothing in the
// shading. The old uniform names stay as the names the shading reads.
#define NEON_RECT_SLOT 0
#define NEON_RECT uRects[NEON_RECT_SLOT]
#define uRectSize              NEON_RECT.rectSize
#define uCornerRadius          NEON_RECT.cornerRadius
#define uLineWidth             NEON_RECT.lineWidth
#define uFilamentFalloff       NEON_RECT.filamentFalloff
#define uIntensity             NEON_RECT.intensity
#define uHuePhase              NEON_RECT.huePhase
#define uGlowRadius            NEON_RECT.glowRadius
#define uBloomStrength         NEON_RECT.bloomStrength
#define uGlowSide              NEON_RECT.glowSide
#define uGlowSideSoftness      NEON_RECT.glowSideSoftness
#define uInsideCutoff          NEON_RECT.insideCutoff
#define uInsideCutoffSoftness  NEON_RECT.insideCutoffSoftness
#define uOutsideCutoff         NEON_RECT.outsideCutoff
#define uOutsideCutoffSoftness NEON_RECT.outsideCutoffSoftness
#define uWinding               NEON_RECT.winding
#define uPerimeterUnread       NEON_RECT.perimeterUnread
#define uUniformCover          NEON_RECT.uniformCover
#define uQuadMargin            NEON_RECT.quadMargin
#define uCornerSkip            NEON_RECT.cornerSkip
#define uGlowCoverLayout       NEON_RECT.glowCoverLayout
#define uGlowCoverSplit        NEON_RECT.glowCoverSplit

// Travelling segments - up to MAX_SEGMENT_BOOSTS independent coloured lights
// on the perimeter. Each vec4 is packed as (position, invSigma, boost,
// hasStops): when .w > 0.5 the segment's colour comes from row `s` of
// uSegmentLUT (its own head-to-tail gradient); when .w == 0 it inherits the
// current base gradient sample. When uSegmentCount == 0 the whole feature is
// skipped in the gather loop.
//
// Here rather than in neon.frag because the gather branches on uSegmentCount;
// every neon program reads it, whichever file it is built from.
//
// Declared in a std140 uniform block (the DALi PunctualLightBlock pattern):
// DALi writes one element per registered property ("uSegments[0]", ...) into
// the block's UBO at the reflected std140 array stride. On desktop GL the
// block is fed from a UBO in neon-renderer.cpp.
layout(std140) uniform SegmentBlock
{
    int  uSegmentCount;
    vec4 uSegments[MAX_SEGMENT_BOOSTS];
};

const float PI      = 3.141592653589793;
const float TWO_PI  = 6.283185307179586;
const float HALF_PI = 1.5707963267948966;

// Perimeter of the rounded rect, in the px uRectSize is in - SCALED px below
// resolutionScale 1.0. Sizes the gather's colour kernel, and neon.frag also
// converts the arc feathers from px to perimeter fractions with it.
float rectPerimeter() {
    float r = clamp(uCornerRadius, 0.0, min(uRectSize.x, uRectSize.y) * 0.5);
    return 2.0 * (uRectSize.x + uRectSize.y - 4.0 * r) + TWO_PI * r;
}

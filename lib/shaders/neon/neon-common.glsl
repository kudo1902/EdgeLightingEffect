// ---------------------------------------------------------------------------
// What the gather pass (neon-gather.frag) and the shading that reads it back
// (neon-shade.glsl) both declare: the fragment position, the rect's shape, the
// segment block and the perimeter's length.
//
// Not a shader: it has no main(). Include after the tuning header.
// ---------------------------------------------------------------------------

precision highp float;

in vec2 vPos;

// The per-RECT values of the shading, in one std140 block. The C++ twin is
// NeonRectData (renderer/neon/neon-rect-block.h): add a member on both sides in the
// same place and run `neon-scale-check uniforms`, which compares the offsets. What
// differs per PASS (uMVP, uResolutionScale, uBlitOwnsCut) stays a plain uniform.
// The gather reads only rectSize and cornerRadius.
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
    // segments, every lit arc over the whole ring with no stops of its own, and a
    // gradient ring opaque at every texel. The filament's walk over the pieces and
    // the gradient's alpha read are then skipped. Set by the CPU
    // (NeonGeometry::IsPerimeterUnread), which must stay at least as strict as
    // every reader of sPos in filamentCover.
    int   perimeterUnread;
    // Non-zero on a ring lit uniformly, where every piece's own coverage IS the
    // gathered one. Set by the CPU from NeonGeometry::IsGlowCoverUnread, the same
    // test that skips baking the coverage table, so the two cannot disagree about
    // whether the table is current.
    int   uniformCover;
    // Px from the rect edge to the draw quad's edge. The emission fades to zero
    // just before it, so the quad never clips the bloom.
    float quadMargin;
    // Px outward from a corner arc's circle past which that arc's halo and bloom
    // are skipped: under a quarter of half an 8-bit level each. See addCornerPiece
    // and NeonGeometry::GetCornerSkip.
    float cornerSkip;
    // The glow coverage table's layout, as it was baked (neon-pieces.glsl,
    // GlowCoverLayout).
    vec4  glowCoverLayout;
    // How each band of that table shares its columns between its straight and
    // its corner - the same numbers the bake was given. See glowCoverInner.
    vec2  glowCoverSplit;
};

layout(std140) uniform RectBlock
{
    NeonRect uRects[NEON_RECT_SLOTS];
};

// THE ONE ACCESSOR: every read of a per-rect value goes through NEON_RECT, under
// the names the shading reads it by.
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

// Travelling segments, up to MAX_SEGMENT_BOOSTS coloured lights on the perimeter,
// each (position, invSigma, boost, hasStops): with .w > 0.5 the colour comes from
// row `s` of uSegmentLUT, else from the base gradient. With uSegmentCount 0 the
// gather skips the feature.
layout(std140) uniform SegmentBlock
{
    int  uSegmentCount;
    vec4 uSegments[MAX_SEGMENT_BOOSTS];
};

const float PI      = 3.141592653589793;
const float TWO_PI  = 6.283185307179586;
const float HALF_PI = 1.5707963267948966;

// Perimeter of the rounded rect, in the px uRectSize is in: SCALED px below
// resolutionScale 1.0.
float rectPerimeter() {
    float r = clamp(uCornerRadius, 0.0, min(uRectSize.x, uRectSize.y) * 0.5);
    return 2.0 * (uRectSize.x + uRectSize.y - 4.0 * r) + TWO_PI * r;
}

#include "neon/neon-sdf.glsl"
#include "neon/neon-fill-coverage.glsl"
precision highp float;

// The opaque fill, drawn behind the neon when opaqueMode != NONE: a rounded-rect
// band of `uOpaqueColor`. The silhouette is an analytic rounded-box SDF read off
// gl_FragCoord, NOT an interpolated varying, so it does not depend on the ring the
// CPU bounds the pass with (NeonInputs::SetupFillGeometry), and it stays exact on
// mobile GLES, where a mediump varying carrying pixel coordinates loses precision.
//
// The cutoffs are the FILL's own pair (NeonRectConfig::opaqueInsideCutoff /
// opaqueOutsideCutoff), not the glow's: positive px distances from the rect edge,
// where each side's fade STARTS. Solid up to size, gone by size + softness. The
// ranges below are where the fill is solid:
//
//   OUTSIDE - fill 0 <= d <= outsideCutoff.
//   INSIDE  - fill -insideCutoff <= d <= 0.
//   BOTH    - fill -insideCutoff <= d <= outsideCutoff (the whole band).
//
// NONE never runs this program. Nor do ALL, and BOTH with neither cutoff enabled:
// they cover every pixel, so the CPU clears instead
// (NeonGeometry::FillsWholeViewport).

out vec4 fragColor;

uniform vec2  uRectSize;
uniform float uCornerRadius;
uniform vec2  uRectCenter;     // rect centre in the effect's frame (gl_FragCoord space less uViewportOrigin, y-up)
uniform vec2  uViewportOrigin; // window position of the effect's (0, 0); 0 for a whole target
uniform int   uOpaqueMode;
uniform float uInsideCutoff;          // Cutoff::size: positive distance INSIDE the edge where the inside fade starts. Disabled sides collapse to a huge sentinel CPU-side.
uniform float uInsideCutoffSoftness;  // feather width in px, running on from uInsideCutoff toward the centre (NeonRectConfig::opaqueInsideCutoff.softness).
uniform float uOutsideCutoff;         // Cutoff::size: positive distance OUTSIDE the edge where the outside fade starts. Disabled sides collapse to a huge sentinel CPU-side.
uniform float uOutsideCutoffSoftness; // feather width in px, running on from uOutsideCutoff away from the rect (NeonRectConfig::opaqueOutsideCutoff.softness).
uniform vec4  uOpaqueColor;           // fill colour; only .rgb is used, .a reserved for a later partial-fill pass

// sdRoundBox and the band boundaries are the glow's own, from neon-sdf.glsl, which
// keeps this edge registered with neon.frag's.

void main() {
    // ONE straight-line path to a single write: no early return above the
    // derivative, and no discard. A return that branches on a uniform reads as
    // free, but the compiler need not prove it uniform, and the derivative after it
    // then puts EVERY fragment on a slower path (~35% measured). A new guard goes
    // in the coverage chain (neon-fill-coverage.glsl), below the derivative.
    //
    // Notes: docs/design/source-notes.md, "No early return above the fill's
    // derivative".

    vec2  localPos = gl_FragCoord.xy - uViewportOrigin - uRectCenter;
    vec2  halfSize = uRectSize * 0.5;
    float d        = sdRoundBox(localPos, halfSize, uCornerRadius);

    // One pixel's width, floored above 0. It is the ramp of the d == 0 rect edge
    // and the floor of each cutoff's feather, whose TOTAL width is that side's
    // softness.
    float aa      = max(sdRoundBoxFwidth(localPos, halfSize, uCornerRadius), 1e-6);
    float coverage = neonFillCoverage(localPos, d, aa, halfSize, uCornerRadius, uOpaqueMode,
                                      vec4(uInsideCutoff, uInsideCutoffSoftness,
                                           uOutsideCutoff, uOutsideCutoffSoftness));

    // No `if (coverage <= 0.0) discard;`: under the premultiplied over a coverage
    // of 0 leaves the target as it was, and discard defeats forward pixel kill on
    // Mali. Notes: docs/design/source-notes.md, "No discard in the fill".

    // Premultiplied. uOpaqueColor.a is not applied: reserved for a partial fill.
    fragColor = vec4(uOpaqueColor.rgb * coverage, coverage);
}

#include "neon-sdf.glsl"
#include "neon-fill-coverage.glsl"
precision highp float;

// Opaque background pass drawn behind the neon when
// config.neon.opaqueMode != NONE. Fills a rounded-rect band with
// `uOpaqueColor` (default black). The silhouette comes from an analytic
// rounded-box SDF read off gl_FragCoord (NOT an interpolated varying), so it
// is independent of the geometry it is drawn on - which is what lets the CPU
// bound this pass with a ring sized to the band (see
// NeonRenderer::setupFillGeometry) instead of shading the whole viewport to
// paint a 20 px band.
//
// highp + gl_FragCoord keeps the SDF exact on mobile GLES (Mali/Tizen), where
// a mediump varying carrying pixel coordinates would lose precision and a
// vertex(highp)->fragment(mediump) varying mismatch can even fail to link.
//
// Cutoffs are positive pixel distances measured from the rect edge along
// their respective sides. They are the FILL's own pair (NeonRectConfig::
// opaqueInsideCutoff / opaqueOutsideCutoff), not the glow's - the two layers
// are bounded independently.
//
// uInsideCutoff / uOutsideCutoff are each Cutoff::size, where the fill's
// fade STARTS: solid up to size, gone by size + softness. The ranges in the
// table below are where the fill is solid; main() places the fade beyond
// them (inMid / outMid).
//
//   NONE    - never dispatched; the CPU skips the pass entirely.
//   OUTSIDE - fill 0 <= d <= outsideCutoff.
//   INSIDE  - fill -insideCutoff <= d <= 0.
//   BOTH    - fill -insideCutoff <= d <= outsideCutoff (the whole band).
//   ALL     - rarely dispatched: coverage is 1 at every pixel, so the CPU
//             normally expresses it as a scissored glClear and no shader runs.
//
// BOTH reaches that same clear whenever NEITHER cutoff is enabled, which is
// the default state of both. Disabled cutoffs arrive as a huge sentinel, so
// dIn saturates positive and dOut negative and the arm below returns coverage
// 1 at every fragment - identical output for the price of shading the whole
// viewport. NeonRenderer::FillsWholeViewport is what catches it.
//
// "Rarely", not "never": a clear ignores the depth and stencil tests, so when
// the host has either enabled the CPU keeps the draw (NeonRenderer::
// ClearClipsLikeDraw) and dispatches this shader over a fullscreen quad. Both
// coverage-1 paths below are therefore live code on that route, not dead
// arms - keep them correct.
//
// The d == 0 rect edge gets exact 1 px box-filter coverage from its pixel
// width (sdRoundBoxFwidth - fwidth(d) without its doubling on a sharp corner);
// each cutoff boundary gets its own side's feather (uInsideCutoffSoftness /
// uOutsideCutoffSoftness). See main().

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
uniform vec4  uOpaqueColor;           // fill colour; only .rgb used today, .a reserved for a later partial-fill pass

// sdRoundBox and the band boundaries (bandOuterDistance, bandInnerDistance)
// are the glow's own, from neon-sdf.glsl - the one copy that keeps this edge
// registered with neon.frag's.

void main() {
    // ONE straight-line path to a single write at the bottom: no early return
    // above the derivative, and no discard anywhere. Both of those are load
    // bearing, and each cost a separate measurement to learn.
    //
    // NO EARLY RETURN. The NONE and ALL guards used to sit here as
    // `fragColor = ...; return;`, ahead of the derivative below. They read as
    // free - they branch on a uniform, so every lane in the draw takes the
    // same side - but the compiler does not get to assume that, and a
    // derivative downstream of a return it cannot prove uniform lands the
    // whole shader on a slower path. Measured at 3840x2160 on a fill covering
    // the surface: 0.29 ms before the returns were added, 0.41 ms with them,
    // 0.26 ms once they moved back into the chain below. That is a ~35%
    // penalty paid by EVERY fragment in EVERY mode, to skip work in two modes
    // the CPU never dispatches (NONE is guarded caller-side, ALL is a
    // scissored glClear). Keep the guards where they are - folded into the
    // coverage chain, below the derivative - and if a new one is ever needed,
    // it goes there too, not up here.
    //
    // NONE is not tested at all: it matches no arm of that chain, so it falls
    // through at coverage 0 and writes transparent black, which is the correct
    // no-op for this pass's blend.

    vec2  localPos = gl_FragCoord.xy - uViewportOrigin - uRectCenter;
    vec2  halfSize = uRectSize * 0.5;
    float d        = sdRoundBox(localPos, halfSize, uCornerRadius);

    // Feather widths. Every width here is a TOTAL width in px, floored at one
    // pixel so nothing can stair-step; the two cutoff ramps are then stored as
    // HALF of that, because smoothstep takes the ramp's extent either side of
    // its CENTRE - which is the fade's midpoint (inMid / outMid, below),
    // softness/2 past the cutoff, not the cutoff itself.
    //   aa    = pixel-crisp AA at boundaries where no soft join is required
    //           (the geometric d=0 rect edge under OUTSIDE/INSIDE modes: the
    //           neon emission is at its brightest there and fully occludes the
    //           fill, so a wider feather would only bleed the fill sideways for
    //           no visual gain). A total width.
    //   inHalf / outHalf
    //         = HALF of each side's cutoff feather: the TOTAL width is the
    //           side's uInsideCutoffSoftness / uOutsideCutoffSoftness floored
    //           at aa, and the ramp runs over [-half, +half] around that
    //           side's fade midpoint - so, at or above the floor, from the
    //           cutoff to cutoff + softness. The fill's own Cutoff pair,
    //           independent of the glow's so fill and emission can taper at
    //           different rates - and independent of each other, so each side
    //           feathers on its own. Applied beyond the -insideCutoff and
    //           +outsideCutoff boundaries respectively so the fill fades off
    //           gently instead of stamping a hard rectangle.
    //
    // Both ramps used to be written as smoothstep(-w, w, x), which spans 2w -
    // TWICE the width being asked for. Two consequences, and they are the same
    // root cause as the d == 0 bug documented below:
    //
    //   - At softness 0 the fallback to aa gave a 2 px ramp centred on
    //     each cutoff, so the outermost and innermost pixel of the band were
    //     both partially covered and the fill read ~1 px narrower per side than
    //     the cutoff asked for.
    //   - At any non-zero softness the fade ran 2x wider than the documented
    //     "feather width in pixels".
    //
    // Halving fixed both: each ramp spans exactly its width, so a pixel wholly
    // inside the band is fully covered and a softness of S px feathers over
    // S px.
    float aa      = max(sdRoundBoxFwidth(localPos, halfSize, uCornerRadius), 1e-6);
    float coverage = neonFillCoverage(localPos, d, aa, halfSize, uCornerRadius, uOpaqueMode,
                                      vec4(uInsideCutoff, uInsideCutoffSoftness,
                                           uOutsideCutoff, uOutsideCutoffSoftness));

    // No `if (coverage <= 0.0) discard;` here, and it is safe to leave out:
    // under this pass's glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA) a coverage
    // of 0 gives dst = 0 + dst * (1 - 0) = dst, so writing transparent black
    // is bit-exact with discarding - 333 offscreen scenes come back
    // byte-identical either way.
    //
    // It buys nothing measurable HERE: restoring the discard and re-running
    // the 3840x2160 cases came back inside noise, because the ring in
    // NeonRenderer::setupFillGeometry already keeps most zero-coverage
    // fragments from being rasterised at all, and the cases it cannot bound
    // are the ones where coverage is 1 and the discard never fires anyway.
    // It is left out because a shader with no discard is the friendlier shape
    // for the Mali / Tizen targets, where discard defeats forward pixel kill -
    // UNVERIFIED on device, but it costs nothing to be on the right side of.

    // Coverage-weighted premultiplied output for
    // glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA): opaque uOpaqueColor.rgb
    // where coverage == 1, smooth AA at boundaries, off-side untouched.
    // uOpaqueColor.a is intentionally not applied yet - reserved for a
    // later premultiplied partial-fill pass.
    fragColor = vec4(uOpaqueColor.rgb * coverage, coverage);
}

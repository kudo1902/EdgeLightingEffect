#ifndef _EDGE_LIGHTING_SPOTLIGHT_TUNING_H_
#define _EDGE_LIGHTING_SPOTLIGHT_TUNING_H_

// ---------------------------------------------------------------------------
// Spotlight constants, shared by spotlight.frag / spotlight-blit.frag and the
// C++ renderer (the strip solve and its sizing). Plain #defines, so one file
// compiles as GLSL ES 3.00 and as C++; ASCII only. They describe ONE falloff,
// so they live together even where one side reads a constant: BOTH apply
// SPOT_MIN_APERTURE / SPOT_MIN_THROW; SPOT_NEAR_FADE,
// SPOT_BLOOM_WINDOW_INNER, SPOT_DITHER_STEPS and SPOT_HIGHLIGHT_KNEE are
// shader only; the rest are CPU only.
//
// THE INVARIANT THIS HEADER CANNOT ENFORCE: SolveConeAcross inverts the WHOLE
// falloff spotlight.frag evaluates, not just these constants. Change the
// falloff's SHAPE without redoing the solve and the strip clips lit pixels,
// silently; the guard is tests/spotlight-strips-test.cpp, which holds
// the strips to a C++ copy of that falloff.
//
// The derivations and measurements: docs/design/tuning-notes.md, "Spotlight".
// ---------------------------------------------------------------------------

// clang-format off

/// Aperture widths over which the beam fades in at the lamp:
/// `smoothstep(-apertureWidth, SPOT_NEAR_FADE * apertureWidth, along)`. Shader
/// only, but the strip depends on it twice: its start covers this fade only up
/// to 2.0, and this fade's slack is what covers the first chord's cut (up to
/// ~1.7 px). tests/spotlight-strips-test.cpp fails if a lit fragment falls
/// outside a strip. Notes: "Near fade".
#define SPOT_NEAR_FADE            1.6

/// The aperture bloom's window:
/// `1 - smoothstep(bloomWindow * SPOT_BLOOM_WINDOW_INNER, bloomWindow, d)`, with
/// `bloomWindow = bloomRadius * SPOT_BLOOM_WINDOW_OUTER` computed per lamp by the
/// renderer. The inverse-square bloom has no natural end, so without it there
/// is no finite strip. _INNER is shader only, _OUTER renderer only. "window" is
/// this cutoff, "reach" where the bloom stops mattering, "support" the strip's.
/// Notes: "Bloom window".
#define SPOT_BLOOM_WINDOW_INNER   0.55
#define SPOT_BLOOM_WINDOW_OUTER   8.0

/// Floors under SpotLight::apertureWidth and SpotLight::throwLength, applied by
/// BOTH spotlight.frag and DeriveLamp so they agree on a degenerate lamp (a 0
/// would divide by zero).
#define SPOT_MIN_APERTURE         1.0
#define SPOT_MIN_THROW            1.0

/// Gaussian exponent across the beam at softness 0 and softness 1:
/// `exp(-(across / halfWidth)^2 * softK)`, softK lerped between these.
/// Renderer only - it lerps and ships softK per vertex.
///
/// Note there is no setting that produces a hard beam edge, by design: the
/// look this renderer targets has no visible cone boundary anywhere, so the
/// control is how broad the gaussian is, never whether it is one.
#define SPOT_SOFT_MAX             3.40
#define SPOT_SOFT_MIN             0.85

/// Ceiling on lamps drawn in one pass. Sizes the VBO allocation ONLY - it is
/// not an array bound in any shader, because per-lamp data rides on vertex
/// attributes rather than in a uniform block. Entries past it are ignored.
///
/// Raising it costs one recompile and a larger (still small) buffer:
/// SPOT_MAX_LAMPS * SPOT_STRIP_SEGMENTS * 6 * 68 bytes.
#define SPOT_MAX_LAMPS            8

/// Quads per lamp along the beam; each sample is widened to its neighbours'
/// midpoints, so a chord bulges outward. The image is identical at any value;
/// LOWERING it spends SPOT_NEAR_FADE's slack (tests/spotlight-strips-test.cpp is
/// the check). Notes: "Strip segments".
#define SPOT_STRIP_SEGMENTS       12

/// Ordered dither, peak to peak in destination steps, by spotlight.frag at
/// scale 1.0 and spotlight-blit.frag below it (never into the reduced buffer):
/// 1.0 is +/- half a step, which cannot round black up. The spotlight's falloff
/// is the flattest in the library, and undithered RGBA8 draws it as
/// straight-edged bands. Shader only; 0.0 disables it. Notes: "Spotlight
/// dither".
#define SPOT_DITHER_STEPS         1.0

/// Where the highlight shoulder bends, as a fraction of full scale: above it
/// the RGB vector is scaled by a C1 Reinhard shoulder on its brightest channel,
/// so a hot lamp keeps its hue rather than clipping to white. 0.30 keeps a
/// driven lamp from streaking down the beam, at the cost of a dimmer pinpoint
/// at low intensity. Per lamp: the renderer's SCREEN blend bounds their sum.
/// Shader only, and safe: it only scales down, far above the
/// visibility floor. 1.0 disables it. Notes: "Highlight knee".
#define SPOT_HIGHLIGHT_KNEE       0.30

/// HALF an 8-bit step - GL rounds to nearest, so this is where a value
/// quantises to zero - and the budget the strip is solved against. The
/// renderer divides it by the ENABLED lamp count, so the rig's clipped
/// remainder stays inside one half step. Notes: "Visibility floor".
#define SPOT_VISIBILITY_FLOOR     (0.5 / 255.0)

// clang-format on

#endif // _EDGE_LIGHTING_SPOTLIGHT_TUNING_H_

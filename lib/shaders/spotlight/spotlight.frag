#include "renderer/spotlight/spotlight-tuning.h"
#include "spotlight/spotlight-dither.glsl"
precision highp float;

// Spotlight fragment stage: one lamp's cone plus its aperture bloom, evaluated in
// that lamp's own frame.
//
// THE FALLOFF, in full, because the renderer's SolveConeAcross inverts exactly this
// to decide where to stop drawing:
//
//   halfW(a) = apertureWidth + max(a, 0) * tanHalfBeam
//
//   cone = exp(-(c / halfW)^2 * softK)                 // soft across the beam
//        * smoothstep(-apertureWidth,
//                     SPOT_NEAR_FADE * apertureWidth, a)  // fade in at the lamp
//        * exp(-max(a, 0) / throwLength)               // fade along the throw
//        * pow(apertureWidth / halfW, spreadFalloff)   // energy spreads as it widens
//
//   bloom = bloomStrength * r^2 / (a^2 + c^2 + r^2)    // inverse-square core
//         * (1 - smoothstep(S * SPOT_BLOOM_WINDOW_INNER, S, d))   // windowed off
//
// The highlight shoulder below is not in the solve and need not be: it only scales
// a fragment DOWN, far above the half step the strip bound is solved against. Three
// of the terms are not obvious:
//
//   The lateral falloff is a GAUSSIAN, not a smoothstep cut: no setting
//   produces a visible beam edge.
//
//   `apertureWidth / halfW` stops a wide beam reading as brighter than a narrow
//   one at equal intensity. Its exponent, SpotLight::spreadFalloff, is 1.0 by
//   default, the only value that conserves energy; below that the beam carries
//   further.
//
//   The bloom's window gives an inverse-square core, which has no natural end,
//   a finite support to draw. See spotlight-tuning.h.
//
// This shader never reads gl_FragCoord: everything arrives interpolated in the
// lamp's frame, or in app space through vApp. So the y-flip in Render is free,
// resolutionScale needs no uniform to shape the light, and a host's viewport origin
// needs no subtraction here.
//
// THE CLIP (SpotlightConfig::clipArea) is COVERAGE applied to the finished shading,
// `lit *= mask`: a clipped beam is the same beam with part of it missing. Before
// the dither, whose offset is under half a step, so the cut region stays black. The
// mask is resolved per fragment, so a reduced buffer would blur its edge: a clipped
// lamp pins the scale to 1.0 (GetClampedSpotScale).
//
// Output is premultiplied colour plus a COVERAGE ALPHA, the brightest channel,
// drawn with a separate-alpha SCREEN: light only adds, lamp order cannot change the
// image, and overlapping lamps approach full scale instead of summing past it. The
// alpha must never be a literal 0: on a surface a compositor or video plane blends
// by alpha, that erases the whole layer.
//
// See docs/guides/spotlight-renderer.md.

in vec2 vLocal;      ///< (along, across) px in this lamp's frame.
in vec2 vApp;        ///< App px, top-left origin, +y down. Clip area only.
flat in vec4 vP0;    ///< tanHalfBeam, throwLength, softK, intensity.
flat in vec4 vP1;    ///< apertureWidth, bloom, bloomRadius, bloomWindow.
flat in vec3 vColor; ///< Linear RGB.
flat in float vClipWeight; ///< 1 where this lamp honours the clip area, else 0.
flat in float vSpreadFalloff; ///< Exponent on the spread term, already clamped.

/// The clip area, in APP coordinates: centre.xy, half extent.xy.
uniform vec4 uClipRect;

/// cornerRadius px, edgeSoftness px, and 1 for KEEP_INSIDE / 0 for KEEP_OUTSIDE.
/// The mode is a LERP WEIGHT: the two answers are each other's complement.
uniform vec3 uClipParams;

out vec4 fragColor;

/// Signed distance to a rounded box centred at the origin, negative inside. @p b is
/// the half extent, @p r the corner radius, already clamped on the CPU to at most
/// the shorter half extent. The same primitive as neon-sdf.glsl's.
float sdRoundBox(vec2 p, vec2 b, float r) {
    vec2 q = abs(p) - b + r;
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - r;
}

/// Coverage the clip area leaves at @p app, in [0, 1]. The caller mixes it against
/// 1.0 with vClipWeight rather than branching.
float spotClipMask(vec2 app) {
    float d = sdRoundBox(app - uClipRect.xy, uClipRect.zw, uClipParams.x);
    // Half the feather either side of the boundary, so edgeSoftness is the full
    // width of the fade. The floor keeps smoothstep's two edges apart at 0, where
    // equal edges are undefined.
    float h = max(uClipParams.y, 1.0e-4) * 0.5;
    float inside = 1.0 - smoothstep(-h, h, d);
    return mix(1.0 - inside, inside, uClipParams.z);
}

/// 1 where this pass writes the caller's framebuffer or an RGBA8 reduced buffer, 0
/// where it writes the half-float one, which spotlight-blit.frag dithers after its
/// bilinear read. The ONE uniform the two paths set differently.
uniform float uDither;

void main() {
    float along = vLocal.x;
    float across = vLocal.y;

    // The eight per-lamp scalars, packed in two vec4s for the vertex attributes,
    // named so the terms below read like the derivation above.
    float tanHalfBeam  = vP0.x;
    float softK        = vP0.z;
    float intensity    = vP0.w;
    float bloomStrength = vP1.y;
    float bloomRadius  = vP1.z;
    // The same floors the renderer's solve applies, so the two agree about
    // what a degenerate lamp means rather than disagreeing near zero.
    float apertureWidth = max(vP1.x, SPOT_MIN_APERTURE);
    float throwLength   = max(vP0.y, SPOT_MIN_THROW);
    float bloomWindow   = max(vP1.w, 1.0);

    float halfW = apertureWidth + max(along, 0.0) * tanHalfBeam;

    float lat = across / halfW;
    float cone = exp(-lat * lat * softK);
    cone *= smoothstep(-apertureWidth, SPOT_NEAR_FADE * apertureWidth, along);
    cone *= exp(-max(along, 0.0) / throwLength);
    // pow is defined here: halfW >= apertureWidth >= SPOT_MIN_APERTURE, and the
    // renderer clamps the exponent to [0, 2].
    //
    // Exponent 1 takes the plain divide because pow(x, 1.0) is exp2(log2(x)) on a
    // GPU and returns x only to within its own precision. The attribute is flat,
    // and the renderer writes an exact 1.0.
    cone *= (vSpreadFalloff == 1.0)
                ? apertureWidth / halfW
                : pow(apertureWidth / halfW, vSpreadFalloff);

    float d2 = along * along + across * across;
    float r2 = bloomRadius * bloomRadius;
    float bloom = bloomStrength * r2 / (d2 + r2);
    bloom *= 1.0 - smoothstep(bloomWindow * SPOT_BLOOM_WINDOW_INNER,
                              bloomWindow, sqrt(d2));

    vec3 lit = vColor * intensity * (cone + bloom);

    // HIGHLIGHT SHOULDER. Nothing above bounds `lit`, and an RGBA8 target clips
    // each channel on its own, which turns a bright amber lamp's core white.
    // Applied to the PEAK CHANNEL and folded back onto the whole vector, so the hue
    // survives.
    //
    // BEFORE the cut below: after it, a half-covered fragment would be compressed
    // less, and moving the clip area would change the shading it only reveals.
    //
    // Reinhard above the knee: at litPeak == K this is exactly K with slope 1, so
    // it joins with no contour, and it approaches 1.0. See
    // docs/design/tuning-notes.md, "Highlight knee".
    float litPeak = max(max(lit.r, lit.g), lit.b);
    if (litPeak > SPOT_HIGHLIGHT_KNEE) {
        float room = 1.0 - SPOT_HIGHLIGHT_KNEE;
        float over = litPeak - SPOT_HIGHLIGHT_KNEE;
        float shouldered = SPOT_HIGHLIGHT_KNEE + room * over / (over + room);
        lit *= shouldered / litPeak;
    }

    // The cut. mix rather than an `if`: one draw call carries both clipped and
    // unclipped lamps.
    lit *= mix(1.0, spotClipMask(vApp), vClipWeight);

    // Coverage = brightest channel, as in neon.frag and lens-flare.frag. Read from
    // `lit` AFTER the clip, so a cut fragment records no coverage either.
    float cov = clamp(max(max(lit.r, lit.g), lit.b), 0.0, 1.0);

    // DITHER. The outer cone is the flattest gradient in this library, one 8-bit
    // step every 13 to 50 px at default settings, and its contours are
    // near-straight rays, so rounding it draws bands with long straight edges. Half
    // a step of noise before the rounding spreads each edge over its band.
    //
    // Rectangular +/- half a step, not triangular +/- one: strictly under half a
    // step cannot take a fragment left at ZERO up to 1, and most of a strip is
    // dark. The same offset on all channels and the coverage, so the hue does not
    // move.
    //
    // vLocal, not vApp or gl_FragCoord: one fragment is one unit of it whatever the
    // lamp's angle, and the pattern travels WITH the beam. Scaled by uDither, which
    // is 0 on the half-float buffer.
    //
    // Notes: docs/design/source-notes.md, "The spotlight's dither".
    float dither = spotDitherOffset(vLocal) * uDither;

    fragColor = vec4(max(lit + dither, 0.0), max(cov + dither, 0.0));
}

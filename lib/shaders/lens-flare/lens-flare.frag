#include "renderer/lens-flare/lens-flare-tuning.h"
#include "lens-flare/lens-flare-dither.glsl"
precision highp float;

// Sun + hexagonal-aperture lens flare. Ported from the Shadertoy
// https://www.shadertoy.com/view/Xlc3D2 - see the LICENSE NOTE below.
//
// LICENSE NOTE
//   Shadertoy shaders default to CC BY-NC-SA 3.0 when the author does not
//   grant a more permissive licence in the source. The referenced shader
//   contains no explicit licence, so this port inherits that restriction.
//   If this library needs to ship in a commercial product, treat this file as
//   a reference implementation and rewrite the elements you keep, OR obtain a
//   permissive re-license from the original author. The prior version in git
//   history (based on Shadertoy 4sX3Rs, explicit Unlicense) is safe to ship.
//
// Structure:
//   10x ghosts    - `circle()` in a loop, each a group of {big pow-based ghost,
//                   ring, hex sprite} at a pseudo-random distance along the sun
//                   axis. Distance and colour are baked by the renderer
//                   (uGhosts).
//   sun rays+core - three layered terms on top, tinted by uSunColor.
//   post          - global exp() vignette away from the sun.
//
// Notes: docs/design/source-notes.md, "What differs from the reference shader".

out vec4 fragColor;

uniform vec2  uResolution;   // Viewport in pixels; used for aspect + normalisation.
uniform vec2  uSunPos;       // Sun centre in the effect's frame, pixels (y-up).
uniform vec2  uViewportOrigin; // Window position of the effect's (0, 0) in the target this pass draws; 0 for an offscreen buffer.
uniform vec4  uSunColor;     // Sun-core / rays tint. Ghosts stay procedural.
uniform float uIntensity;    // Master brightness multiplier.
uniform float uSpread;       // Ghost strength (0 = suppress ghosts, 1 = reference look).
uniform float uSize;         // Sun-core / rays size scale (1 = reference); ghosts unaffected.
uniform float uRotation;     // Ray-angle offset in radians; drives sun/ray spin.
uniform float uRayDensity;   // Angular density of the ray pattern (see the doc block on the ray recipe).
uniform float uGhostSpacing;  // Ghost placement stretch along the sun axis (1 = reference). Scales spread only, not colour/size.
uniform float uGhostSize;     // Uniform per-ghost size/falloff exponent, shared by every ghost so they all read the same size.
uniform vec2  uFlareCenter;   // Ghost convergence point in normalised screen coords (0..1, y-down). (0.5, 0.5) = screen centre.
uniform float uBloomRadiusSq; // Squared radius outside which a ghost's bloom term is exactly zero. Derived from uGhostSize on the CPU; see lens-flare-tuning.h.
uniform float uRingRadiusSq;  // Squared radius outside which a ghost's ring term is exactly zero. Same derivation.
uniform float uRingFloor;     // Lower bound sin(l * 30) must clear before a ghost's ring term can be non-zero. Same derivation.
uniform float uHexRadiusSq;   // Squared radius, in the hex sprite's own units, outside which its coverage is exactly zero. Same derivation.
uniform float uHexPx;         // How far the hex sprite's argument steps per pixel: FLARE_HEX_SCALE / uResolution.y. Its closed-form edge width.
uniform float uDither;        // 1 where this pass writes an 8-bit target (the caller's at 1.0, the RGBA8 fallback buffer), 0 into the half-float buffer, whose blit dithers.

// Per-ghost table, baked by the renderer (BakeGhostTable): xyz is a ghost's final
// colour, w its distance along the sun axis. Pure functions of the ghost index and
// the config, so CPU work: ghostOffset, ghostColor and ghostTint reach the shader
// only through it.
layout(std140) uniform GhostBlock
{
    vec4 uGhosts[FLARE_GHOST_COUNT];
};

// Hex aperture sprite: anti-aliased *inside* coverage, 1 within the hexagon and 0
// outside, the edge feathered over one pixel of the polygon distance.
//
// The distance is the hexagon's support function: p projected onto the nearest of
// the six edge normals. For a convex regular polygon that is also the normal with
// the LARGEST projection, so it is a plain max of dot products, with no atan;
// opposite normals differ only in sign, so three abs()-ed dots cover all six.
//
// HEX_AXIS_* are dir(k * 2 PI / 6 - 0.2) for k = 0, 1, 2, in (sin, cos) convention,
// with a +0.2 radian aperture roll.
//
// Notes: docs/design/source-notes.md, "The hex sprite without an atan".
const vec2 HEX_AXIS_0 = vec2(-0.198669331,  0.980066578);
const vec2 HEX_AXIS_1 = vec2( 0.749428406,  0.662085390);
const vec2 HEX_AXIS_2 = vec2( 0.948096722, -0.317982085);

// HEX_SPAN_* are |n.x| + |n.y| for each axis above: how far the support
// distance moves per pixel along that axis, in units of uHexPx. Change an axis
// and its span with it; FLARE_HEX_SPAN_MAX bounds all three.
const float HEX_SPAN_0 = 1.178735909;
const float HEX_SPAN_1 = 1.411513796;
const float HEX_SPAN_2 = 1.266078807;

// NOT fwidth(d): circle() gates this sprite, and a derivative in non-uniform
// control flow is undefined. q steps uHexPx per pixel on both axes, so on the
// winning axis n the width is exactly uHexPx * (|n.x| + |n.y|). Derivation in
// docs/design/tuning-notes.md, "The ghost gates and their derivations".
float hexCoverage(vec2 q)
{
    float d0 = abs(dot(q, HEX_AXIS_0));
    float d1 = abs(dot(q, HEX_AXIS_1));
    float d2 = abs(dot(q, HEX_AXIS_2));

    float d    = d0;
    float span = HEX_SPAN_0;
    if (d1 > d)
    {
        d    = d1;
        span = HEX_SPAN_1;
    }
    if (d2 > d)
    {
        d    = d2;
        span = HEX_SPAN_2;
    }

    float w = max(uHexPx * span, FLARE_HEX_EDGE_FLOOR);
    return 1.0 - smoothstep(FLARE_HEX_APOTHEM - w, FLARE_HEX_APOTHEM + w, d);
}

// One ghost group at parametric distance `dist` along the sun axis.
//
// All three terms are exactly zero outside a disc whose radius depends only on
// `size` and the buffer height, so each is gated on the bound the renderer solved
// for it, squared distance against squared radius. A constant those bounds share
// with the terms lives in lens-flare-tuning.h: change one without the derivation
// and ghost pixels are clipped.
//
// No derivative may be taken in here: the gates make the control flow non-uniform.
vec3 circle(vec2 p, float size, float dist, vec2 sunUV, vec3 color)
{
    // Bloom. `pow` is strictly increasing, so lq inside the bloom radius is
    // exactly the condition for a non-zero term, not an approximation of it.
    vec2  bp  = p + sunUV * dist;
    float lq2 = dot(bp, bp);
    float c   = 0.0;
    if (lq2 < uBloomRadiusSq)
    {
        c = max(FLARE_BLOOM_CUT - pow(sqrt(lq2), size * FLARE_BLOOM_EXP), 0.0) * 50.0;
    }

    // Ring. The disc test turns away almost every fragment for one dot product.
    // Inside it uRingFloor bounds the pow from below, so the sin is tested first
    // and the pow paid for only on the thin annuli where the term can be non-zero.
    vec2  rp  = p + sunUV * (dist * 4.0);
    float lr2 = dot(rp, rp);
    float c1  = 0.0;
    if (lr2 < uRingRadiusSq)
    {
        float l  = sqrt(lr2) + size * FLARE_RING_L_BIAS;
        float sl = sin(l * 30.0);
        // No ring at or below the shift: a uGhostSize under 0.6 puts l there near
        // the centre, where pow would take a negative base, which is undefined.
        if (sl > uRingFloor && l > FLARE_RING_SHIFT)
        {
            c1 = max(FLARE_RING_BIAS - pow(l - FLARE_RING_SHIFT, FLARE_RING_EXP) + sl, 0.0) * 3.0;
        }
    }

    // Flat hex sprite with an anti-aliased edge, gated on the hexagon's
    // circumradius widened by the widest edge hexCoverage can use.
    vec2  q  = bp * FLARE_HEX_SCALE + 0.9;
    float s  = 0.0;
    if (dot(q, q) < uHexRadiusSq)
    {
        s = hexCoverage(q) * 0.05;
    }

    // Brightness comes from the (c + c1 + s) shape terms and hue from the
    // baked table, so ghosts keep their falloff whatever the tint.
    return (c + c1 + s) * color - 0.01;
}

// A ray slot's hashed length scale, in [0.15, 1.0]: see the ray recipe in
// main. @p slot is a whole number in [0, N).
float rayLength(float slot)
{
    return 0.15 + 0.85 * fract(sin(slot * 43.7583) * 12345.67);
}

void main()
{
    vec2  fragPx = gl_FragCoord.xy - uViewportOrigin;
    vec2  uv     = fragPx / uResolution - 0.5;
    vec2  sunUV  = uSunPos         / uResolution - 0.5;
    float aspect = uResolution.x / uResolution.y;
    uv.x    *= aspect;
    sunUV.x *= aspect;

    vec3 color = vec3(0.0);

    // Ghost convergence point ("optical centre"), from the normalised screen coord
    // (0..1, y-down) to this shader's aspect-corrected, y-up, centre-origin space.
    vec2 flareCentre = vec2((uFlareCenter.x - 0.5) * aspect,
                            0.5 - uFlareCenter.y);

    // --- Ghost groups scattered along the sun -> flare-centre axis.
    // ghostP puts dist 0 at flareCentre and ghostAxis is the flareCentre -> sun
    // direction, so the line runs through both; dist ~ -1 is the sun. uGhostSpacing
    // stretches the placement alone.
    //
    // Every term is multiplied by uSpread, and zero is a documented setting
    // ("suppress ghosts"), so the whole block is skipped there. A uniform, so
    // uniform control flow.
    if (uSpread != 0.0)
    {
        vec2 ghostP    = uv    - flareCentre;
        vec2 ghostAxis = (sunUV - flareCentre) * uGhostSpacing;
        for (int i = 0; i < FLARE_GHOST_COUNT; i++)
        {
            color += circle(ghostP, uGhostSize, uGhosts[i].w, ghostAxis, uGhosts[i].xyz) * uSpread;
        }
    }

    // --- Sun rays + core; tint governed by uSunColor. uSize > 1 grows the disc. The
    // ray extent is NOT scaled by uSize: how far the rays reach is set by the
    // global exp(1 - sunDist) envelope.
    //
    // Ray recipe for a "sunburst" look:
    //   primary  = pow(|sin(a * N/2)|, 8)  -> N very thin countable spikes.
    //   sub      = pow(|cos(a * N/2)|, 20) -> even thinner "sparkle" needles at
    //              the half-angles between primaries. Fainter (0.15 weight).
    //   lenMod   = per-slot hash-based length scale in [0.15, 1.0] (rayLength).
    //              Slot boundaries land at primary valleys, so the primary never
    //              shows the jump from one slot's length to the next.
    //   subLen   = the sub needles' length. They PEAK on the boundaries, so each
    //              takes the mean of the two slots it straddles: one slot's length
    //              on each half draws a straight radial seam down the needle.
    const float TWO_PI = 6.28318530717958647692;
    // atan(0, 0) is undefined in GLSL, and the sun can sit on a pixel centre.
    // Substituting x = 1 there gives 0; every other pixel takes the unchanged call.
    vec2  toSun   = vec2(uv.x - sunUV.x, uv.y - sunUV.y);
    float a       = atan(toSun.y, (toSun.x == 0.0 && toSun.y == 0.0) ? 1.0 : toSun.x) + uRotation;
    float sunDist = length(uv - sunUV);
    float sDist   = sunDist / max(uSize, 1e-3);
    vec3  sunTint = uSunColor.rgb;

    float N        = float(uRayDensity);
    float aWrapped = mod(a, TWO_PI);
    float slot     = floor(aWrapped * N / TWO_PI);
    float lenMod   = rayLength(slot);
    // The sub needle centred on boundary k takes the mean length of the slots below
    // and above it: constant across the needle, and changing only at the slot
    // centres, where the needle is exactly 0. `slot` is one of the two, so this
    // costs one more hash. The wrap is spelled out because mod()'s division need
    // not return a whole number on a GPU, and a needle reading slot N instead of 0
    // is a seam.
    float k        = floor(aWrapped * N / TWO_PI + 0.5);
    float below    = (k < 1.0) ? N - 1.0 : k - 1.0;
    float above    = (k >= N) ? 0.0 : k;
    float subLen   = 0.5 * (lenMod + rayLength((slot == below) ? above : below));
    float primary  = pow(abs(sin(a * N * 0.5)), 8.0)  * lenMod;
    float sub      = pow(abs(cos(a * N * 0.5)), 20.0) * subLen * 0.15;
    float ray      = primary + sub;

    // Softening floors: they give each falloff an intrinsic scale, so its peak is
    // finite and `size` does not act as a second brightness knob (a pure power law
    // is scale free). They bite only near sDist = 0, and also remove the divide by
    // zero at the sun's exact centre.
    const float CORE_SOFT = 0.35; // core term, k = 5
    const float HAZE_SOFT = 0.02; // haze term, k = 1/20
    const float GLOW_SOFT = 0.10; // glow term, k = 1/2

    float core = 0.1 / (pow(sDist * 5.0,  5.0)        + CORE_SOFT);
    float haze = 0.1 / (pow(sDist * 10.0, 1.0 / 20.0) + HAZE_SOFT);
    float glow = 0.1 / (pow(sDist * 4.0,  0.5)        + GLOW_SOFT);

    color += core * ray / 20.0 * sunTint;
    color += (haze + ray / 8.0) * sunTint;
    color += glow * 4.0 * vec3(0.2, 0.21, 0.3) * 4.0 * sunTint;

    // --- Global falloff around the sun (kept from reference).
    color *= exp(1.0 - sunDist) / 5.0;

    color = max(color, 0.0) * uIntensity;

    // Premultiplied "over": alpha driven by the brightest channel so bright
    // cores occlude and thin ghost wings blend additively.
    float alpha = clamp(max(max(color.r, color.g), color.b), 0.0, 1.0);

    // Clamped here because the half-float buffer below 1.0 does not clamp on write,
    // and the blit's bilinear read would spread the saturated core a texel wider
    // than it draws at 1.0.
    color = min(color, vec3(1.0));

    // DITHER: the haze's gradients cross an 8-bit level only every 20 to 600 px,
    // and rounding them draws wide contour rings. Skipped where the flare drew
    // nothing and, on the half-float buffer, left to the blit
    // (lens-flare-dither.glsl).
    if (uDither > 0.0 && alpha > 0.0) {
        color = max(color + flareDitherOffset(fragPx), 0.0);
    }
    fragColor = vec4(color, alpha);
}

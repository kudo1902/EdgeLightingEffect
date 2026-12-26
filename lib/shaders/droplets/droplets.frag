#include "renderer/droplets/droplets-tuning.h"
precision highp float;

// ---------------------------------------------------------------------------
// Rain-on-glass droplets, confined to a band along the rounded-rect perimeter.
//
// Rain falls DOWN: the field is hashed in screen space with one global gravity
// direction and does not flow around the perimeter. The perimeter decides where the
// rain shows and how big the drops are:
//
//   * A rounded-box SDF masks everything outside a band of @c uBandWidth
//     pixels, on the side @c uGlowSide selects (OUTSIDE outward from the edge,
//     INSIDE inward, BOTH centred on it).
//   * Cell size comes from @c uBandWidth, not from the viewport, so drops fit
//     the band however thin it is.
//
// Two mechanisms keep the thin band from slicing the drops, neither of which moves
// one:
//
//   * Whole-drop fade (@ref BandFade): a drop is faded by where its CENTRE sits
//     across the band, so it fades in and out as a whole.
//   * Trail LENGTH follows the band's orientation. Down a vertical run a trail
//     can stretch the whole cell; across a horizontal one it is cut to a
//     fraction of the band's thickness. Trails inherit their head's band fade.
//
// Layer *amplitudes* also follow the orientation: trickles on the sides, beads
// along the top and bottom. Amplitude only, never position, so the grid stays
// unsheared.
//
// Both have to stay continuous through the corners, so neither may read the SDF's
// GRADIENT: it flips 90 degrees over about a pixel along a corner's inner diagonal,
// and anything derived from it inherits a hard seam. @ref BandAcross samples the
// field at the point of interest, and the orientation mix reads per-axis face
// distances.
//
// Drops are self-lit: a transparent body, a crescent rim and a specular dot. No
// framebuffer capture and no refraction, which is invisible over the smooth glow
// behind the band.
//
// Droplet field adapted from the well-known Shadertoy rain technique (grid-hashed
// trickling drops with trails; see "Heartfelt" by Martijn Steinrucken / The Art of
// Code and its many forks, e.g. tdG3Rw).
// ---------------------------------------------------------------------------

#define GLOW_SIDE_BOTH    0
#define GLOW_SIDE_INSIDE  1
#define GLOW_SIDE_OUTSIDE 2

/// One droplet cell spans this many uv units. The grid is (12, 2) cells per uv unit
/// with a 6:1 tall aspect, so dividing screen pixels by (CELL_UV * cellPx) makes
/// one cell cellPx wide and 6 * cellPx tall, the room the trail needs.
#define CELL_UV 12.0

/// Trail length on a horizontal run, as a fraction of the band's thickness: all the
/// room a tail has there, so well under 1.0.
#define TRAIL_FLAT_SPAN 0.7

/// ...and no longer than this many drop diameters. Without it the tail's character
/// depends on @c uLanes: a bead at one lane, a streak at four.
#define TRAIL_FLAT_DROPS 2.0

in vec2 vPos; ///< Rect-local px from the band quad; we drive UVs off gl_FragCoord.
out vec4 fragColor;

uniform vec2  uRectSize;          ///< Rect size (px).
uniform vec2  uRectCenter;        ///< Rect centre (px) in the effect's frame.
uniform vec2  uViewportOrigin;    ///< Window position of the effect's (0, 0); 0 for a whole target.
uniform float uCornerRadius;
/// The droplet field's own time: clock time * DROPLET_TIME_SCALE * speed, wrapped
/// into [0, DROPLET_TIME_PERIOD) on the CPU in double. See DROPLET_HASH_ROWS for
/// why the wrap leaves no seam.
uniform float uDropTime;
uniform float uAmount;
uniform int   uLanes;             ///< Droplet lanes across the band (>= 1).
uniform vec4  uTint;
uniform int   uGlowSide;          ///< GLOW_SIDE_BOTH / INSIDE / OUTSIDE.
uniform float uGlowSideSoftness;  ///< Band-boundary feather width in pixels.
uniform float uBandWidth;         ///< Band thickness in pixels; also sets droplet size.
uniform float uBandOffset;        ///< Gap in pixels between the rect edge and the band's inner boundary.

// Rect frame for the current fragment, set once at the top of main() and read by
// the droplet field.
float gBandWidth;   ///< Band thickness in px (>= 1).
vec2  gHalfSize;    ///< Rect half-extents in px.
vec2  gRectLocal;   ///< This fragment's position in rect-local px.
float gRuns;        ///< 1 where the band runs vertically, 0 where horizontal.

/// Rising ramp. Needs a < b: GLSL leaves smoothstep undefined for reversed or
/// equal edges, so a falling one is @ref Fall.
#define S(a, b, t) smoothstep(a, b, t)

/// Falling ramp: 1 at or below @p lo, 0 at or above @p hi, for lo < hi.
float Fall(float lo, float hi, float t) {
    float k = clamp((hi - t) / (hi - lo), 0.0, 1.0);
    return k * k * (3.0 - 2.0 * k);
}

// ---------------------------------------------------------------------------
// Hash helpers
// ---------------------------------------------------------------------------

vec3 N13(float p) {
    vec3 p3 = fract(vec3(p) * vec3(0.1031, 0.11369, 0.13787));
    p3 += dot(p3, p3.yzx + 19.19);
    return fract(vec3((p3.x + p3.y) * p3.z, (p3.x + p3.z) * p3.y, (p3.y + p3.z) * p3.x));
}

float N(float t) {
    return fract(sin(t * 12345.564) * 7658.76);
}

float Saw(float b, float t) {
    return S(0.0, b, t) * Fall(b, 1.0, t);
}

float sdRoundBox(vec2 p, vec2 b, float r) {
    vec2 q = abs(p) - b + r;
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - r;
}

// ---------------------------------------------------------------------------
// Band
// ---------------------------------------------------------------------------

/// Band coordinate of an arbitrary rect-local point: 0 at the band's inner
/// boundary, 1 at its outer. The band mask and the per-drop fade both go
/// through here, so the two can never disagree about where the band is.
float BandAcross(vec2 localPx) {
    float sdl = sdRoundBox(localPx, gHalfSize, uCornerRadius);
    float depth; ///< Into the band, measured from its inner boundary outward.
    if (uGlowSide == GLOW_SIDE_INSIDE)
    {
        depth = -sdl - uBandOffset;
    }
    else if (uGlowSide == GLOW_SIDE_OUTSIDE)
    {
        depth = sdl - uBandOffset;
    }
    else
    {
        // Straddle the edge: the band is centred on sd = 0.
        depth = sdl + gBandWidth * 0.5 - uBandOffset;
    }
    return depth / gBandWidth;
}

/// Fade a whole drop by where its CENTRE sits across the band, rather than letting
/// the band mask slice its body.
///
/// @param offsetPx fragment-minus-centre, in pixels. @param radiusPx the drop's
/// radius, in pixels.
///
/// The band coordinate is sampled at the centre itself, not linearised from this
/// fragment along the SDF normal: the normal flips along a corner's inner diagonal,
/// which cuts every drop straddling it.
///
/// Full brightness once the drop clears both boundaries by its own radius, gone
/// once its centre is a radius outside. The radius ratio is clamped below 0.5 so
/// the two ramps cannot overlap, or a drop wider than the band could never reach
/// full brightness.
float BandFade(vec2 offsetPx, float radiusPx) {
    float aC = BandAcross(gRectLocal - offsetPx);
    float r = clamp(radiusPx / gBandWidth, 0.02, 0.45);
    return S(-r, r, aC) * Fall(1.0 - r, 1.0 + r, aC);
}

// ---------------------------------------------------------------------------
// Droplet field (screen space, gravity-aligned)
// ---------------------------------------------------------------------------
//
// Cells are 6:1 tall so each drop has room for its trail. uv.y increases upward, so
// advancing the pattern along +uv.y makes drops travel downward.
//
// @c uvToPx is how many pixels one uv unit spans for this call; it differs per
// layer (the fine layer is sampled at uv * 1.85).

vec2 DropLayer(vec2 uv, float t, float uvToPx) {
    vec2 baseUV = uv;
    uv.y += t * 0.75;
    vec2 a = vec2(6.0, 1.0);
    vec2 grid = a * 2.0;
    vec2 id = floor(uv * grid);

    float colShift = N(id.x); ///< Per-column phase so columns do not fall in lockstep.
    uv.y += colShift;
    id = floor(uv * grid);

    // The row is hashed modulo DROPLET_HASH_ROWS: the uDropTime wrap scrolls both
    // layers by exactly that many rows (droplets-tuning.h), so the cells that
    // scroll into view after it hash as the ones before it did.
    vec3 n = N13(id.x * 35.2 + mod(id.y, DROPLET_HASH_ROWS) * 2376.1);
    vec2 st = fract(uv * grid) - vec2(0.5, 0.0);

    float x = n.x - 0.5;
    float y = baseUV.y * 20.0;
    float wiggle = sin(y + sin(y));
    x += wiggle * (0.5 - abs(x)) * (n.z - 0.5);
    x *= 0.7;

    float ti = fract(t + n.z);
    y = (Saw(0.85, ti) - 0.5) * 0.9 + 0.5;
    vec2 p = vec2(x, y);
    float d = length((st - p) * a.yx);
    // (st - p) * a.yx is the offset from the centre in cell WIDTHS, isotropic,
    // which makes `d` a true radius and lets one scalar convert it to pixels.
    float cellWidthPx = uvToPx / grid.x;
    // BandFade resolves the drop's centre from this offset, so anywhere in the cell
    // it yields the HEAD's fade. The trail reuses it, so a tail does not outlive
    // its drop.
    float headFade = BandFade((st - p) * a.yx * cellWidthPx, 0.4 * cellWidthPx);
    float mainDrop = Fall(0.0, 0.4, d) * headFade;

    // Trail length: to the top of the cell on a vertical run, TRAIL_FLAT_SPAN of
    // the band's thickness on a horizontal one, in pixels, so it is the same for
    // both trickle layers. `r` also drives the tail's width, so a short tail is a
    // narrow one and tapers to a teardrop.
    float flatPx = min(TRAIL_FLAT_SPAN * gBandWidth, TRAIL_FLAT_DROPS * 0.8 * cellWidthPx);
    float flatLen = min(flatPx / (6.0 * cellWidthPx), 1.0 - y);
    float trailLen = max(mix(flatLen, 1.0 - y, gRuns), 0.02);
    float r = sqrt(Fall(y, y + trailLen, st.y));
    // The tail's width, kept off 0 so its ramps never have equal edges; past the
    // tip, where `r` is 0, the terms are multiplied by `r` and stay 0.
    float width = max(r, 1.0e-4);
    float cd = abs(st.x - x);
    float trail = Fall(0.15 * width * width, 0.23 * width, cd);
    float trailFront = S(-0.02, 0.02, st.y - y);
    trail *= trailFront * r * r * headFade;

    // Beads shed along the trail.
    y = baseUV.y;
    float trail2 = Fall(0.0, 0.2 * width, cd);
    y = fract(y * 10.0) + (st.y - 0.5);
    float dd = length(st - vec2(x, y));
    float droplets = Fall(0.0, 0.3, dd) * trail2;

    float m = mainDrop + droplets * r * trailFront * headFade;
    return vec2(m, trail);
}

/// Static condensation beads: they fade in and out in place. They carry the
/// horizontal runs of the band, where rain cannot streak, so the cell size is set
/// for a comfortable count per band.
float StaticDrops(vec2 uv, float t, float uvToPx) {
    // Cells are square here, so one scalar converts cell units to pixels.
    float cellSizePx = uvToPx / (CELL_UV * 0.85);
    uv *= CELL_UV * 0.85;
    vec2 id = floor(uv);
    uv = fract(uv) - 0.5;
    vec3 n = N13(id.x * 107.45 + id.y * 3543.654);
    vec2 p = (n.xy - 0.5) * 0.7;
    float d = length(uv - p);
    float fade = Saw(0.025, fract(t + n.z));
    return Fall(0.0, 0.3, d) * fract(n.z * 10.0) * fade *
           BandFade((uv - p) * cellSizePx, 0.3 * cellSizePx);
}

vec2 Drops(vec2 uv, float t, float l0, float l1, float l2, float uvToPx) {
    float s = StaticDrops(uv, t, uvToPx) * l0;
    vec2 m1 = DropLayer(uv, t, uvToPx) * l1;
    vec2 m2 = DropLayer(uv * 1.85, t, uvToPx / 1.85) * l2;

    float c = s + m1.x + m2.x;
    c = S(0.3, 1.0, c);
    // m1/m2 are already scaled by l1/l2: do not weight the trail channel again.
    return vec2(c, max(m1.y, m2.y));
}

// ---------------------------------------------------------------------------

void main() {
    vec2 fragPx = gl_FragCoord.xy - uViewportOrigin; ///< Position in the effect's frame.
    vec2 p = fragPx - uRectCenter; ///< Rect-local pixels.
    vec2 halfSize = uRectSize * 0.5;
    float bandWidth = max(uBandWidth, 1.0);

    // Rect frame for the droplet field, which has to evaluate the band at
    // arbitrary points (drop centres), not just at this fragment.
    gBandWidth = bandWidth;
    gHalfSize = halfSize;
    gRectLocal = p;

    float across = BandAcross(p); ///< 0 at the inner boundary, 1 at the outer.

    // Early bail, before any droplet work. Widened by DROPLET_BAND_GUARD because
    // BandFade reads a drop's neighbourhood.
    //
    // The OUTER bound on anything this shader can write: the renderer sizes its
    // draw ring from the same constant (droplets-tuning.h), so the two change
    // together.
    if (across < -DROPLET_BAND_GUARD || across > 1.0 + DROPLET_BAND_GUARD)
    {
        discard;
    }

    // Band boundary feather, in the same normalised units. Floored at a quarter of
    // the band, so whatever still overhangs after the per-drop fade vignettes out.
    float soft = clamp(max(uGlowSideSoftness, bandWidth * 0.25) / bandWidth, 0.02, 0.5);
    float bandMask = S(0.0, soft, across) * Fall(1.0 - soft, 1.0, across);
    if (bandMask <= 0.0)
    {
        discard;
    }

    // --- Droplet grid ----------------------------------------------------
    // `lanes` is how many drops sit side by side across the band.
    float lanes = float(max(uLanes, 1));
    float cellPx = bandWidth / lanes;
    float uvToPx = CELL_UV * cellPx;
    vec2 uv = fragPx / uvToPx;

    float t = uDropTime;

    // --- Orientation-aware layer mix -------------------------------------
    // How vertical the local run of band is. `q` is the per-axis distance to the
    // rounded rect's faces, so q.x - q.y is strongly positive down the left/right
    // runs, where rain can streak, strongly negative along the top/bottom, where it
    // can only bead, and crosses zero at the corners. Face distances, not the SDF
    // gradient, which creases there.
    vec2 q = abs(p) - halfSize + uCornerRadius;
    float runs = S(-bandWidth, bandWidth, q.x - q.y); ///< 1 where the band is vertical.
    gRuns = runs;

    float rain = clamp(uAmount, 0.0, 1.0);
    // The trickling layers are active everywhere: on horizontal runs the drops
    // cross the band, as rain passing a narrow slit. Static condensation is a mild
    // base density, weighted higher on the horizontal runs.
    float staticDrops = S(-0.5, 1.0, rain) * mix(1.6, 0.5, runs);
    float layer1 = S(0.25, 0.75, rain);
    float layer2 = S(0.0, 0.5, rain);

    vec2 c = Drops(uv, t, staticDrops, layer1, layer2, uvToPx);

    // Height-field gradient in cell space.
    //
    // Gated on c.x because the two taps are two more FULL evaluations of the
    // droplet field, and most in-band fragments are the gaps between drops, where
    // c.x is exactly 0. The skip is EXACT: nrm reaches the output only through
    // these two terms, and c.x = 0 annihilates both:
    //
    //   rim  = pow(clamp(c.x * (1 - c.x) * 4, 0, 1), 1.5)  -> 0
    //   spec = pow(max(0, dot(nrm, lightDir)), 16) * c.x    -> 0
    //
    // Keep that true of any new reader of nrm. c.x alone, NOT the trail channel
    // c.y: the trail's light never reads nrm.
    vec2 nrm = vec2(0.0);
    if (c.x > 0.0)
    {
        vec2 e = vec2(0.001, 0.0);
        float cx = Drops(uv + e.xy, t, staticDrops, layer1, layer2, uvToPx).x;
        float cy = Drops(uv + e.yx, t, staticDrops, layer1, layer2, uvToPx).x;
        vec2 normal = vec2(cx - c.x, cy - c.x);
        nrm = normal / max(length(normal), 1e-5);
    }

    // --- Water shading ---------------------------------------------------
    // Water has no pigment, so a drop's body stays mostly transparent and two
    // things are drawn on top:
    //
    //   rim  - a crescent at the drop's edge, from the drop MASK
    //          (c.x * (1 - c.x) * 4), not the height-field gradient, which
    //          saturates across the whole drop. It re-forms around a fading drop's
    //          shrinking silhouette, since BandFade attenuates the mask.
    //   spec - one tight hotspot per drop.
    float rim = pow(clamp(c.x * (1.0 - c.x) * 4.0, 0.0, 1.0), 1.5);
    vec2 lightDir = normalize(vec2(-0.4, 0.8));
    // Weight the rim toward the lit side. An evenly bright ring reads as a
    // soap bubble; a real drop catches the light as a crescent.
    float facing = dot(nrm, lightDir) * 0.5 + 0.5;
    rim *= 0.35 + 0.65 * facing;
    float spec = pow(max(0.0, dot(nrm, lightDir)), 16.0) * c.x;

    float bright = clamp(rim * 0.5 + spec * 0.6 + c.y * 0.25, 0.0, 1.0);

    // Composite premultiplied: a faint tinted body suggests refraction the
    // drop doesn't actually do, then self-lit highlights add on top.
    vec3 bodyColor = uTint.rgb;
    float bodyAlpha = c.x * 0.10;

    vec3 premul = bodyColor * bodyAlpha + vec3(1.0) * bright;
    float dropAlpha = clamp(bodyAlpha + bright, 0.0, 1.0);

    // uTint.a scales the whole drop's visibility; the output is premultiplied, so
    // it scales colour and alpha alike. bandMask is the guaranteed zero at the
    // boundary.
    float alpha = bandMask * dropAlpha * uTint.a;
    if (alpha <= 0.0)
    {
        discard;
    }

    fragColor = vec4(premul * bandMask * uTint.a, alpha);
}

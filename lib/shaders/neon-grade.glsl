// ---------------------------------------------------------------------------
// The neon's grade: the tone map from linear light to the output, and the output
// dither. One copy, because the field composites have to agree with neon.frag to
// the bit.
//
// Not a shader: it has no main(). Include after the tuning header
// (TONE_MAP_SHOULDER, GAMMA_EXPONENT, OUTPUT_DITHER_LSB).
// ---------------------------------------------------------------------------

precision highp float;

// Window position of the effect's (0, 0) in the target the caller draws into.
// Subtract it from gl_FragCoord wherever a fragment's position is read, so the
// output is a function of the pixel's place in the EFFECT's frame. Set by every
// pass that draws the caller's target.
uniform vec2 uViewportOrigin;

// Hue-preserving Reinhard: tone-map the peak channel and scale the others by the
// same ratio. Per channel, a warm mix desaturates (orange -> peach) as R saturates
// first.
vec3 neonToneMap(vec3 result) {
    float peak = max(max(result.r, result.g), result.b);
    float mapped = peak / (peak + TONE_MAP_SHOULDER);
    result = result * (mapped / max(peak, 1e-6));
    return pow(result, vec3(GAMMA_EXPONENT));
}

// Interleaved gradient noise in +/- OUTPUT_DITHER_LSB / 2 levels, so the rounding
// to 8 bits breaks the glow's slow gradients into noise instead of contour rings. A
// pure function of the pixel, no time term, so a frame is reproducible and the blit
// and the edge ring draw one noise field across their seam. Colour only: the blend
// is premultiplied, and noise on alpha would cancel it over a bright background.
//
// Only for a write to the caller's framebuffer: an offscreen buffer is read back
// filtered, which averages the noise into blotches.
vec3 neonDither(vec3 c) {
    // A constant test, so OUTPUT_DITHER_LSB 0 compiles the noise out rather
    // than computing it and multiplying it by 0.
    if (OUTPUT_DITHER_LSB <= 0.0) {
        return c;
    }
    float n = fract(52.9829189 * fract(dot(gl_FragCoord.xy - uViewportOrigin, vec2(0.06711056, 0.00583715))));
    return c + (n - 0.5) * (OUTPUT_DITHER_LSB / 255.0);
}

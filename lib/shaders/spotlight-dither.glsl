precision highp float;

// The spotlight's output dither, shared by the two programs that write the layer to
// the caller's framebuffer: spotlight.frag at resolutionScale 1.0 and
// spotlight-blit.frag below it. Not a shader: no main(). Include after
// spotlight-tuning.h (SPOT_DITHER_STEPS).
//
// ONLY for a write to the caller's 8-bit target, never to the reduced buffer: the
// blit reads that back bilinearly, which averages the noise into blotches one
// buffer texel wide.

/// Interleaved gradient noise, in [-0.5, 0.5).
///
/// NOT the fract(sin(dot(...))) hash: it feeds sin an argument in the tens of
/// thousands, and on a GPU that rounds it coarsely the noise degenerates into a
/// second set of bands.
///
/// @p p is in PIXELS of the target being written: one step must be one destination
/// pixel. spotlight.frag hands it vLocal, a rotation plus a translation of the
/// framebuffer; spotlight-blit.frag the destination pixel, from its interpolated
/// position, not gl_FragCoord (see there).
float spotDither(vec2 p) {
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715)))) - 0.5;
}

/// The dither offset to add to a colour and its coverage alike: +/-
/// SPOT_DITHER_STEPS / 2 levels of an 8-bit target.
///
/// Strictly under half a step at SPOT_DITHER_STEPS 1.0, so the rounding cannot take
/// a fragment the falloff left at ZERO up to 1: dark regions do not speckle.
float spotDitherOffset(vec2 p) {
    return spotDither(p) * (SPOT_DITHER_STEPS / 255.0);
}

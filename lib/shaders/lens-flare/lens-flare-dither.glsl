precision highp float;

// The lens flare's output dither, shared by the two programs that write the layer
// to the caller's framebuffer: lens-flare.frag at resolutionScale 1.0 and
// lens-flare-blit.frag below it. Not a shader: no main(). Include after
// lens-flare-tuning.h (FLARE_DITHER_STEPS).
//
// ONLY for a write to the caller's 8-bit target, never to the reduced buffer: the
// blit reads that back bilinearly, which averages the noise into blotches one
// buffer texel wide.
//
// COLOUR ONLY, not the coverage alpha, unlike the spotlight's: this layer
// composites premultiplied over, where the same noise on both would cancel against
// a bright destination.

/// Interleaved gradient noise scaled to +/- FLARE_DITHER_STEPS / 2 levels of an
/// 8-bit target: strictly under half a level at 1.0, so the rounding cannot move a
/// channel already at an exact level.
///
/// @p p is in PIXELS of the target being written: one step must be one destination
/// pixel.
float flareDitherOffset(vec2 p) {
    float n = fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715)))) - 0.5;
    return n * (FLARE_DITHER_STEPS / 255.0);
}

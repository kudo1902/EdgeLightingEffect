#include "renderer/lens-flare/lens-flare-tuning.h"
#include "lens-flare/lens-flare-dither.glsl"
precision highp float;

// LensFlareRenderer's composite of its reduced buffer over the caller's
// framebuffer, below resolutionScale 1.0. Drawn with neon.vert over an NDC quad at
// an identity uMVP, so vPos is NDC, under the premultiplied over.
//
// This is where the scaled path DITHERS: once per destination pixel, after the
// bilinear read, never into the buffer, whose noise the filter would average into
// blotches. On the RGBA8 fallback lens-flare.frag dithers into the buffer as well
// (uDither 1).
//
// For speed, as in spotlight-blit.frag: the pixel position comes from vPos and
// uViewportSize, not gl_FragCoord, and an EMPTY texel writes an exact 0, so the
// blend can skip it and a host target that is not 8 bits gets no noise there.

in vec2 vPos;
out vec4 fragColor;

uniform sampler2D uSource;

/// The caller's viewport in pixels - what the blit's NDC quad covers - so
/// `uv * uViewportSize` is the destination pixel the dither is keyed on.
uniform vec2 uViewportSize;

void main() {
    vec2 uv = vPos * 0.5 + 0.5; // NDC [-1,1] (identity MVP) -> UV
    vec4 c = texture(uSource, uv);
    if (c == vec4(0.0)) {
        fragColor = vec4(0.0);
        return;
    }
    // Colour only; see lens-flare-dither.glsl.
    fragColor = vec4(max(c.rgb + flareDitherOffset(uv * uViewportSize), 0.0), c.a);
}

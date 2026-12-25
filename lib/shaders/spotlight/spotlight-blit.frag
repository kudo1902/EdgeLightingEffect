#include "renderer/spotlight/spotlight-tuning.h"
#include "spotlight/spotlight-dither.glsl"
precision highp float;

// SpotlightRenderer's composite of its reduced buffer over the caller's
// framebuffer, below resolutionScale 1.0. Drawn with neon.vert over an NDC quad at
// an identity uMVP, so vPos is NDC, under the layer's screen blend.
//
// This is where the scaled path DITHERS: once per destination pixel, after the
// bilinear read, never into the buffer, whose noise the filter would average into
// blotches. The same offset on colour and coverage, since the layer's alpha screens
// as its colour does. On the RGBA8 fallback spotlight.frag dithers into the buffer
// as well (uDither 1).
//
// TWO THINGS HERE ARE FOR SPEED, both measured, because this pass covers the whole
// viewport:
//
//   - the pixel position comes from vPos and uViewportSize, NOT gl_FragCoord,
//     which alone cost 1.29x the frame (AMD Radeon Pro 5300M).
//   - an EMPTY texel writes an exact 0, a write the blend can skip.
//
// Notes: docs/design/source-notes.md, "What the blit does for speed".

in vec2 vPos;
out vec4 fragColor;

uniform sampler2D uSource;

/// The caller's viewport in pixels - what the blit's NDC quad covers - so
/// `uv * uViewportSize` is the destination pixel the dither is keyed on.
uniform vec2 uViewportSize;

void main() {
    vec2 uv = vPos * 0.5 + 0.5; // NDC [-1,1] (identity MVP) -> UV
    vec4 c = texture(uSource, uv);
    float dither = spotDitherOffset(uv * uViewportSize);
    fragColor = (c == vec4(0.0)) ? vec4(0.0) : max(c + dither, 0.0);
}

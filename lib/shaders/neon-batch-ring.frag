#define NEON_NO_CULL
#include "renderer/neon-tuning.h"
#include "neon-common.glsl"
#include "neon-pieces.glsl"
#include "neon-sdf.glsl"
#include "neon-grade.glsl"
#include "neon-shade.glsl"
#include "neon-batch.glsl"

// Pass 2c with several rects drawing: rect uSelf's edge ring. Its own light is
// shaded here at full resolution, every other rect's read from its window, the
// sum tone-mapped once, masked (this rect's cut at full resolution) and
// dithered. Where two rings cross, the lower index draws the pixel and the
// other rect's line is its reduced-resolution window.

uniform int uSelf; ///< This ring's index in BatchBlock.

void main() {
    vec2 p  = gl_FragCoord.xy - uViewportOrigin;
    vec2 px = fwidth(vPos);

    NeonEdge edge;
    vec3 own = neonShade(false, edge);

    // Where this rect's mask is 0 its light only weighs on the others'
    // (neon-batch.glsl's M), and it must weigh what it weighs in the blit: the
    // window's value - a guard band of light past the cut, nothing further -
    // not the uncut full-resolution shading.
    float cut = batchCut(uSelf, vPos, px);
    if (cut <= 0.0) {
        own = batchWindow(uSelf, p);
    }
    float e    = batchPeak(own);
    vec4 colour = batchResolve(p, px, uSelf, own, e, e * cut * batchFills(uSelf, p, px));

    // After the shading: its derivative must be taken before any discard.
    if (!batchInRing(uSelf, p)) {
        discard;
    }
    for (int k = 0; k < uSelf; ++k) {
        if (batchInRing(k, p)) {
            discard;
        }
    }
    colour.rgb = neonDither(colour.rgb);
    fragColor  = colour;
}

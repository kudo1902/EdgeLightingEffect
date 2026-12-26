#define NEON_NO_CULL
#define NEON_BATCH_TILES_READ
#include "renderer/neon/neon-tuning.h"
#include "neon/neon-common.glsl"
#include "neon/neon-pieces.glsl"
#include "neon/neon-sdf.glsl"
#include "neon/neon-grade.glsl"
#include "neon/neon-shade.glsl"
#include "neon/neon-batch.glsl"

// Pass 2c with several rects drawing: rect uSelf's edge ring. Its own light is
// shaded here at full resolution, every other rect's read from its window,
// each under its own mask (this rect's cut at full resolution), tone-mapped
// once and dithered. Where two rings cross, the lower index draws the pixel and
// reads the other rect's light from its full-resolution crossing tile.

uniform int uSelf; ///< This ring's index in BatchBlock.

void main() {
    vec2 p = gl_FragCoord.xy - uViewportOrigin;

    NeonEdge edge;
    vec3 own = neonShade(false, edge);

    BatchSum sum = batchNone();
    batchAdd(sum, own, batchCut(uSelf, vPos) * batchFills(uSelf, p));
    batchAddWindows(sum, p, uSelf);
    vec4 colour = batchShade(sum);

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

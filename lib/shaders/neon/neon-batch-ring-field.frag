#define NEON_BATCH_TILES_READ
#include "renderer/neon/neon-tuning.h"
#include "neon/neon-grade.glsl"
#include "neon/neon-sdf.glsl"
#include "neon/neon-field-common.glsl"
#include "neon/neon-batch.glsl"
#include "neon/neon-ring-lookup.glsl"

// neon-batch-ring.frag with this rect's own light read from the ring's baked
// field (neon-ring-field.frag's lookup) instead of shaded.

uniform int  uSelf; ///< This ring's index in BatchBlock.

void main() {
    vec2 p = gl_FragCoord.xy - uViewportOrigin;
    if (!batchInRing(uSelf, p)) {
        discard;
    }
    for (int k = 0; k < uSelf; ++k) {
        if (batchInRing(k, p)) {
            discard;
        }
    }

    vec3 own = fieldLinear(texelFetch(uField, ringTexel(vPos), 0).rg);

    BatchSum sum = batchNone();
    batchAdd(sum, own, batchCut(uSelf, vPos) * batchFills(uSelf, p));
    batchAddWindows(sum, p, uSelf);
    vec4 colour = batchShade(sum);
    colour.rgb  = neonDither(colour.rgb);
    fragColor   = colour;
}

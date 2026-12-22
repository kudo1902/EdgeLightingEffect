#include "renderer/neon-tuning.h"
#include "neon-grade.glsl"
#include "neon-sdf.glsl"
#include "neon-field-common.glsl"
#include "neon-batch.glsl"

// neon-batch-ring.frag with this rect's own light read from the ring's baked
// field (neon-ring-field.frag's lookup) instead of shaded.

uniform vec2 uRingLo;   ///< As neon-ring-field.frag's.
uniform vec4 uRingHole;
uniform vec2 uRingRows;
uniform int  uSelf;     ///< This ring's index in BatchBlock.

void main() {
    vec2 p  = gl_FragCoord.xy - uViewportOrigin;
    vec2 px = fwidth(vPos); // above every discard
    if (!batchInRing(uSelf, p)) {
        discard;
    }
    for (int k = 0; k < uSelf; ++k) {
        if (batchInRing(k, p)) {
            discard;
        }
    }

    ivec2 q    = ivec2(floor(vPos - uRingLo));
    ivec4 hole = ivec4(uRingHole);
    ivec2 texel;
    if (q.y < hole.y)
    {
        texel = q;
    }
    else if (q.y >= hole.w)
    {
        texel = ivec2(q.x, q.y - hole.w + hole.y);
    }
    else if (q.x < hole.x)
    {
        texel = ivec2(q.y - hole.y, int(uRingRows.x) + q.x);
    }
    else
    {
        texel = ivec2(q.y - hole.y, int(uRingRows.y) + q.x - hole.z);
    }
    vec3 own = fieldLinear(texelFetch(uField, texel, 0).rg);

    float cut = batchCut(uSelf, vPos, px);
    if (cut <= 0.0) {
        own = batchWindow(uSelf, p); // as neon-batch-ring.frag
    }
    float e     = batchPeak(own);
    vec4 colour = batchResolve(p, px, uSelf, own, e, e * cut * batchFills(uSelf, p, px));
    colour.rgb  = neonDither(colour.rgb);
    fragColor   = colour;
}

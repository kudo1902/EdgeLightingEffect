#include "renderer/neon-tuning.h"
#include "neon-grade.glsl"
#include "neon-sdf.glsl"
#include "neon-batch.glsl"
precision highp float;

// Pass 2b with several rects drawing: ONE draw, over the box of every rect's
// lit band, in place of each rect's blit. The colour is the shared buffer (the
// tone-mapped sum, read bilinearly) under the exact-weight mask M of the rects
// at the pixel (neon-batch.glsl). Pixels inside a rect's ring belong to that
// ring, pixels outside every lit band to nobody.

uniform sampler2D uSource;  ///< The shared buffer: the tone-mapped sum, viewport grid.
uniform vec2      uUVScale; ///< The effect-frame pixel position to its uv.
uniform vec2      uUVOffset;

out vec4 fragColor;

void main()
{
    vec2 p     = gl_FragCoord.xy - uViewportOrigin;
    vec2 px    = fwidth(p); // above every discard
    int  count = int(uBatchInfo.x);
    bool lit   = false;
    for (int k = 0; k < count; ++k) {
        if (batchInRing(k, p)) {
            discard;
        }
        lit = lit || batchInBand(k, p);
    }
    if (!lit) {
        discard;
    }

    float sumE = 0.0;
    float sumM = 0.0;
    for (int k = 0; k < count; ++k) {
        float e = batchPeak(batchWindow(k, p));
        if (e <= 0.0) {
            continue;
        }
        sumE += e;
        sumM += e * batchCut(k, p - uBatch[k].centerHalf.xy, px) * batchFills(k, p, px);
    }
    float mask = sumE > 0.0 ? sumM / sumE : 0.0;

    vec4 colour = textureLod(uSource, p * uUVScale + uUVOffset, 0.0) * mask;
    colour.rgb  = neonDither(colour.rgb);
    fragColor   = colour;
}

#include "renderer/neon-tuning.h"
#include "neon-grade.glsl"
#include "neon-sdf.glsl"
#include "neon-batch.glsl"
precision highp float;

// Pass 2b with several rects drawing, where a mask meets another rect's light
// or fill: the CPU cuts the frame's blit (neon-batch-cells.h) and draws only
// those pixels with this program - the rest are each rect's ordinary blit of
// the shared buffer, and the rings are pass 2c's. It sums the windows of the
// rects lit here, masked, and tone-maps once (neon-batch.glsl).

out vec4 fragColor;

void main()
{
    BatchSum sum = BatchSum(vec3(0.0), 0.0, 0.0);
    batchAddWindows(sum, gl_FragCoord.xy - uViewportOrigin, -1);
    vec4 colour = batchShade(sum);
    colour.rgb  = neonDither(colour.rgb);
    fragColor   = colour;
}

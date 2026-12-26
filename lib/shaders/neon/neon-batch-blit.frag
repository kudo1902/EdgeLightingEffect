#include "renderer/neon/neon-tuning.h"
#include "neon/neon-grade.glsl"
#include "neon/neon-sdf.glsl"
#include "neon/neon-batch.glsl"
precision highp float;

// Pass 2b with several rects drawing, where a mask meets another rect's light
// or fill: the CPU cuts the frame's blit (neon-batch-cells.h) and draws only
// those pixels with this program - the rest are each rect's ordinary blit of
// the shared buffer, and the rings are pass 2c's. It sums the windows of the
// rects lit here, masked, and tone-maps once (neon-batch.glsl).

out vec4 fragColor;

void main()
{
    BatchSum sum = batchNone();
    batchAddWindows(sum, gl_FragCoord.xy - uViewportOrigin, -1);
    vec4 colour = batchShade(sum);
    colour.rgb  = neonDither(colour.rgb);
    fragColor   = colour;
}

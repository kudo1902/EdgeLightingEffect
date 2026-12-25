#include "renderer/neon/neon-tuning.h"
#include "neon/neon-grade.glsl"
precision highp float;

// The shared buffer while several rects' glows are summed (NeonRenderer):
// each texel of the linear sum, tone-mapped once, with the grade's alpha. It
// holds the neon as the frame shows it at the resolution scale - no cut, no
// cutoffs, no fills, as the buffer always has.

uniform sampler2D uSum; ///< The sum of the rects' linear windows, on the viewport grid.

out vec4 fragColor;

void main()
{
    vec3 light  = texelFetch(uSum, ivec2(gl_FragCoord.xy), 0).rgb;
    vec3 result = neonToneMap(min(light, vec3(NEON_LINEAR_MAX)));
    fragColor = vec4(result, clamp(max(result.r, max(result.g, result.b)), 0.0, 1.0));
}

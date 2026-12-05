precision highp float;

// The combine pass of the neon's shared buffer (NeonRenderer::renderCombinePass):
// copies one rect's reduced buffer into the combined shared buffer, texel for
// texel. The blend that stacks the rects back to front, premultiplied over
// (GL_ONE, GL_ONE_MINUS_SRC_ALPHA), is fixed-function state, so this program
// is a fetch and nothing else.
//
// Every rect's reduced buffer is a window of the same viewport grid the
// combined buffer covers whole, so the source texel under a fragment is the
// fragment's own grid position less the source's origin on the grid (0 for a
// buffer that covers it): no filtering, no uv, no resolution. The draw's
// viewport is the rect's write window, in grid texels, so only the texels
// that can hold light are copied. No dither, no cut, no cutoffs: the shared
// buffer holds none of them.

uniform sampler2D uCombineSource;
uniform vec2 uSourceOrigin; // whole texels; vec2 because ShaderProgram has no ivec2 upload

out vec4 fragColor;

void main()
{
    fragColor = texelFetch(uCombineSource, ivec2(gl_FragCoord.xy) - ivec2(uSourceOrigin), 0);
}

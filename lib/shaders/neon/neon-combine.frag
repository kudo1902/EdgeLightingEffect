precision highp float;

// Copies one rect's reduced buffer into the combined shared buffer, texel for texel
// (NeonRenderer::renderCombinePass); the premultiplied over that stacks the rects
// back to front is fixed-function state.
//
// Every rect's buffer is a window of the viewport grid the combined buffer covers
// whole, so the source texel is the fragment's grid position less the source's
// origin. The draw's viewport is the rect's write window.

uniform sampler2D uCombineSource;
uniform vec2 uSourceOrigin; // whole texels; vec2 because ShaderProgram has no ivec2 upload

out vec4 fragColor;

void main()
{
    fragColor = texelFetch(uCombineSource, ivec2(gl_FragCoord.xy) - ivec2(uSourceOrigin), 0);
}

// ---------------------------------------------------------------------------
// The hue-invariant field's composite: what pass 1c's (neon-field.frag, into the
// reduced buffer) and the edge ring's (neon-ring-field.frag, onto the caller's
// framebuffer) share.
//
// Under a rotating hue only the gathered hues move from frame to frame. Everything
// else is a function of the config and the geometry, and enters the colour
// linearly:
//
//     neon.frag   = tonemap( col * Fa + segColHue * Fs )
//
// So neon-field-bake.frag bakes Fa and Fs once, and a frame is the gather plus a
// composite: read the field, read the hues, tone-map (neonToneMap, neon.frag's
// own). Without segments Fs is 0 and the field is one channel (R16F); with them it
// is two (RG16F), and uFieldSegments says which.
//
// A term in neonShade that reads a hue non-linearly, or reads time, breaks this:
// extend the bake and the composites together, or narrow IsFieldEligible.
//
// Not a shader: it has no main(). Include after neon-grade.glsl and neon-sdf.glsl.
// ---------------------------------------------------------------------------

precision highp float;

in vec2 vPos;
out vec4 fragColor;

uniform sampler2D uField;       ///< Fa (.r) and, with segments, Fs (.g): R16F or RG16F; NEAREST.

// The one-sided cut and the cutoffs, as the shading they stand in for takes
// them (UploadEdgeMaskUniforms): the ring's at scale 1.0, pass 1b's at the
// reduced scale; a disabled cutoff at CUTOFF_NEUTRALISED.
#define GLOW_SIDE_BOTH    0
#define GLOW_SIDE_INSIDE  1
#define GLOW_SIDE_OUTSIDE 2
uniform vec2  uRectSize;
uniform float uCornerRadius;
uniform int   uGlowSide;
uniform float uGlowSideSoftness;
uniform float uInsideCutoff;
uniform float uInsideCutoffSoftness;
uniform float uOutsideCutoff;
uniform float uOutsideCutoffSoftness;
uniform sampler2D uGather;      ///< The gather buffer: the hue in .rgb.
uniform sampler2D uGatherSeg;   ///< Its second attachment: the segment hue in .rgb. Read only when uFieldSegments is set.
uniform int       uFieldSegments; ///< 1 when the field carries Fs in .g (the config has segments), else 0.
uniform float     uFieldGain;   ///< I / I0: the neon's intensity over the one the field was baked at; exactly 1 but while it moves. Scales Fa only - the segments do not take the intensity.
uniform vec2      uGatherUVScale;
uniform vec2      uGatherUVOffset;

// The field texel @p field under the hues gathered at vPos, tone-mapped. The gain
// scales a field baked at another intensity to this one; at exactly 1 it changes no
// bit. The segments' term takes no gain: their emission does not read the
// intensity.
vec3 fieldLinear(vec2 field) {
    vec2 gatherUV = vPos * uGatherUVScale + uGatherUVOffset;
    vec3 col = textureLod(uGather, gatherUV, 0.0).rgb;

    vec3 linear = col * (field.r * uFieldGain);
    if (uFieldSegments != 0) {
        vec3 segColHue = textureLod(uGatherSeg, gatherUV, 0.0).rgb;
        linear += segColHue * field.g;
    }
    return linear;
}

vec3 fieldShade(vec2 field) {
    return neonToneMap(fieldLinear(field));
}

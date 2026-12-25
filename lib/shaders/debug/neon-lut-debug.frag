precision highp float;

// Debug: the baked gradient ring along a strip centred on the rect.

in vec2 vPos;
out vec4 fragColor;

uniform sampler2D uGradientLUT;
uniform vec2  uStripHalfSize; ///< half-width, half-height of the strip in local px.
uniform float uHuePhase; ///< hueRotationRate integrated over the clock, in double on the CPU (PhaseAccumulator).

void main() {
    // Local x in [-halfW, +halfW] to u in [0, 1], under the neon's own hue phase,
    // so the strip shows what the perimeter reads this frame.
    float u = vPos.x / (2.0 * uStripHalfSize.x) + 0.5;
    u -= uHuePhase;
    vec4 lut = texture(uGradientLUT, vec2(u, 0.5));
    // Scaled by the baked alpha, so the strip shows the EMISSION: a stop faded to
    // alpha 0 reads black, as on the perimeter. The strip itself is opaque.
    fragColor = vec4(lut.rgb * lut.a, 1.0);
}

precision highp float;

// Spotlight strip vertex stage. Every lamp is a strip of quads hugging its own
// support, and its scalars ride along as vertex attributes rather than in a uniform
// block, so there is no per-index array to bind.
//
//   - aP0 / aP1 / aColor / aClipWeight carry the SAME value on every vertex of a
//     lamp's strip; `flat` only spares the interpolation.
//   - aLocal varies: the renderer pre-rotates each corner into the lamp's own
//     frame, so the fragment stage never touches a sin or a cos.
//
// aPos is in APP coordinates - origin top-left, +y DOWN, the same space as
// Shape::geometry.position. uMVP carries a y-flipped ortho that maps it to clip
// space (SpotlightRenderer::drawLamps).
//
// vApp forwards aPos to the fragment stage, where the clip area is evaluated. The
// projection is an ortho, so it reads the same app pixel whatever buffer the strips
// are drawn into. The clip's EDGE still resolves at that buffer's pitch, which is
// why a clipped lamp pins resolutionScale to 1.0 (GetClampedSpotScale).

layout(location = 0) in vec2 aPos;   ///< App px, top-left origin, +y down.
layout(location = 1) in vec2 aLocal; ///< (along, across) px in the lamp's frame.
layout(location = 2) in vec4 aP0;    ///< tanHalfBeam, throwLength, softK, intensity.
layout(location = 3) in vec4 aP1;    ///< apertureWidth, bloom, bloomRadius, bloomWindow.
layout(location = 4) in vec3 aColor; ///< Linear RGB, baked from colorTemp on the CPU.
// A WEIGHT: the fragment stage mixes with it rather than branching. Not
// gl_Position's clip space.
layout(location = 5) in float aClipWeight; ///< 1 where this lamp honours the clip area, else 0.
/// Exponent on the cone's spread term - SpotLight::spreadFalloff, clamped.
/// Its own attribute because aP0 and aP1 are full; see StripVertex.
layout(location = 6) in float aSpreadFalloff;

out vec2 vLocal;
out vec2 vApp;
flat out vec4 vP0;
flat out vec4 vP1;
flat out vec3 vColor;
flat out float vClipWeight;
flat out float vSpreadFalloff;

uniform mat4 uMVP;

void main() {
    vLocal = aLocal;
    vApp = aPos;
    vP0 = aP0;
    vP1 = aP1;
    vColor = aColor;
    vClipWeight = aClipWeight;
    vSpreadFalloff = aSpreadFalloff;
    gl_Position = uMVP * vec4(aPos, 0.0, 1.0);
}

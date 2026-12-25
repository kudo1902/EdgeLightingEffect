precision highp float;

// INVARIANT, because two programs have to agree on it to the bit. NeonRenderer
// splits the frame between the blit (neon-blit.frag) and the edge ring: two vertex
// arrays that share their boundary vertices, so the rasteriser gives every pixel to
// exactly one of them - but only if both programs compute the same gl_Position from
// the same aPos and uMVP, which GLSL does not promise across separately compiled
// programs without this qualifier. Without it the ring's edge can show a 1 px seam.
// See NeonInputs::SetupRingGeometry.
//
// Every renderer compiles this file. The qualifier moves no pixel: 36 captures
// across all layers are byte-identical with and without it.
invariant gl_Position;

layout(location = 0) in vec2 aPos;

out vec2 vPos;

uniform mat4 uMVP;

void main() {
    vPos = aPos;
    gl_Position = uMVP * vec4(aPos, 0.0, 1.0);
}

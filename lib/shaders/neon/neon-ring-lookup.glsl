// The ring field's texel for the fragment: neon-ring-field.frag's lookup, for
// the batched ring and the crossing tile that read the field in linear form.
//
// Not a shader: it has no main().

uniform vec2 uRingLo;   ///< As neon-ring-field.frag's.
uniform vec4 uRingHole;
uniform vec2 uRingRows;

ivec2 ringTexel(vec2 local) {
    ivec2 q    = ivec2(floor(local - uRingLo));
    ivec4 hole = ivec4(uRingHole);
    if (q.y < hole.y)
    {
        return q;
    }
    if (q.y >= hole.w)
    {
        return ivec2(q.x, q.y - hole.w + hole.y);
    }
    if (q.x < hole.x)
    {
        return ivec2(q.y - hole.y, int(uRingRows.x) + q.x);
    }
    return ivec2(q.y - hole.y, int(uRingRows.y) + q.x - hole.z);
}

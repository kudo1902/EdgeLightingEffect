// ---------------------------------------------------------------------------
// The rounded box's signed distance, its antialiasing width and the cutoff band's
// two boundaries: one copy for the programs that have to agree on the shape to the
// pixel - the glow, the blit, the field composites and the opaque fill.
//
// Not a shader: it has no main(). It reads no uniform and no constant.
// ---------------------------------------------------------------------------

precision highp float;

float sdRoundBox(vec2 p, vec2 b, float r) {
    vec2 q = abs(p) - b + r;
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - r;
}

// One pixel's width in sdRoundBox's units, for the box filter across the outline,
// from the distance's analytic gradient.
//
// Never fwidth(d): it differences d across a 2x2 quad, and on a sharp corner's
// vertex pixel the quad can hold BOTH outside neighbours, so it reads 2 and doubles
// every ramp sized from it, on whichever corners the quad's parity hits. The
// gradient is 1 there, as along the edges.
//
// @p px is fwidth(p): exact because every caller's p is the rect's own frame
// through an unrotated orthographic transform, so each screen axis moves one axis
// of p. q and length(max(q, 0)) are sdRoundBox's own.
float sdRoundBoxWidth(vec2 p, vec2 b, float r, vec2 px) {
    vec2  q  = abs(p) - b + r;
    vec2  qp = max(q, 0.0);
    float l  = length(qp);
    vec2  g  = (q.x > 0.0 && q.y > 0.0) ? qp / l
             : ((q.x > q.y) ? vec2(1.0, 0.0) : vec2(0.0, 1.0));
    return dot(g, px);
}

// The derivative form: px is fwidth(p), so this must be taken in uniform
// control flow. A caller that discards first takes fwidth(p) itself at the
// top and calls sdRoundBoxWidth.
float sdRoundBoxFwidth(vec2 p, vec2 b, float r) {
    return sdRoundBoxWidth(p, b, r, fwidth(p));
}

// --- Band boundary distances -------------------------------------------
// Signed distances to the band's two boundaries: dIn >= 0 means "past the inside
// cutoff", dOut <= 0 means "within the outside cutoff".
//
// INNER: d + cut. Inside the shape the SDF is already per-axis, so the boundary is
// square at cornerRadius 0 and a parallel curve above it.
//
// OUTER: d - cut whenever cornerRadius > 0, the parallel curve, so the band keeps a
// uniform width. At cornerRadius 0 that curve would be an arc round a SHARP corner,
// so there the box is offset per-axis and the corner stays square; the band is then
// ~1.41x wider across the diagonal, which is unavoidable.
//
// A disabled cutoff's huge sentinel makes both masks 1.
float bandOuterDistance(vec2 p, float d, vec2 halfSize, float r, float cut) {
    if (r > 1e-4) { return d - cut; }
    vec2 b = halfSize + vec2(cut);
    return sdRoundBox(p, b, 0.0);
}
float bandInnerDistance(float d, float cut) {
    return d + cut;
}

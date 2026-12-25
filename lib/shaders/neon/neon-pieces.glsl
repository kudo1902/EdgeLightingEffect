// ---------------------------------------------------------------------------
// The emitter's pieces, shared by neon.frag and the glow coverage bake and fill.
//
// Not a shader: it has no main(). Include after the tuning header. Three things
// live here because both sides need them to agree to the texel:
//
//   - minimaxAtan, the atan both sides develop a corner with.
//   - arcTangentSegment, how a corner arc is developed onto a straight line:
//     neon.frag integrates a corner's halo and bloom along it, and the bake
//     convolves the corner's coverage along the same line.
//   - the table's layout, as a forward map (where a piece's coverage is read)
//     next to its inverse (what each texel holds). The two must be exact
//     inverses.
//
// Every length here is in one unit the caller chooses - px in neon.frag, perimeter
// fractions in the bake. The layout depends only on ratios.
// ---------------------------------------------------------------------------

precision highp float;

// Own names: neon-common.glsl, which neon.frag also includes, declares PI and
// HALF_PI as constants, and the bake does not include it.
#define PIECES_PI      3.141592653589793
#define PIECES_HALF_PI 1.5707963267948966

// --- A cheaper two-argument atan ----------------------------------------
// An octant-reduced minimax polynomial in place of the driver's atan(y, x), the
// shading's hottest transcendental: 1.07-1.11x on animated frames on an AMD Radeon
// Pro 5300M. Its error is at most 1.7e-6 rad. Undefined only where atan(y, x) is
// (both zero), where it returns 0.
//
// Measure on each target GPU before trusting the gain.
float minimaxAtan(float y, float x) {
    float ax = abs(x);
    float ay = abs(y);
    float t  = min(ax, ay) / max(max(ax, ay), 1e-30);
    float s  = t * t;
    float r  = t * (0.99997726 + s * (-0.33262347 + s * (0.19354346 + s * (-0.11643287 +
               s * (0.05265332 + s * -0.01172120)))));
    r = (ay > ax) ? PIECES_HALF_PI - r : r;
    r = (x < 0.0) ? PIECES_PI - r : r;
    return (y < 0.0) ? -r : r;
}

// --- Corner arcs, developed onto their tangent -------------------------
// Above cornerRadius 0 the emitter turns through four quarter arcs, and an arc has
// no elementary antiderivative under either kernel. This develops each onto a
// straight line: the tangent at whichever ARC POINT IS NEAREST the fragment,
// carrying the arc's full length PI*r/2, split about that point. So the
// perpendicular distance is the true one wherever the fragment faces the arc
// (|length(w) - r|), and the arc abuts the trimmed straights in arclength.
//
// `w` is the fragment's offset from the arc centre in that corner's own frame: x
// along the outward normal of one incident edge, y along the other's. The arc is
// exactly the first quadrant of `w`, from +x (one tangent point) to +y (the other),
// and clamping the direction into it is max(w, 0). Off the ends the nearest point
// is a tangent point: the +x end when w.x >= w.y.
//
// THE DEVELOPMENT RATE IS NOT r. The exact distance to the point at angle dphi from
// the nearest one is
//
//     D^2 = a^2 + (2*sqrt(rho*r)*sin(dphi/2))^2,   rho = length(w)
//
// so the tangent coordinate's slope at the foot is sqrt(rho*r). The arc is
// developed at rate lam = sqrt(rho * min(rho, r)) and the measure put back by
// scaling the segment by r / lam, `w` of the returned vec4. The inner branch's rate
// has to be rho for the clamp to join smoothly; at rate r every line through an
// arc's centre creases, a dark cross at the middle of a circle. On the arc itself
// lam is r and the weight 1, so the NORM factors keep their calibration.
//
// Returns (a, t1, t2, weight) for haloSegment / bloomSegment; the caller multiplies
// the segment by .w. Arclength q from the +x end sits at t1 + q / weight.
//
// `u` is the direction of the arc point the arc is developed about, which
// arcTangentSegment below picks; the bake also calls this with each of the two
// fallback directions, behind the centre where the pick flips.
//
// Re-time a sharp-cornered scene too after touching this: it pays for the registers
// without running a line of it.
//
// Notes: docs/design/source-notes.md, "The corner arcs' development rate".
vec4 arcTangentSegmentAbout(vec2 w, float r, vec2 u) {
    // Arclength from the +x tangent point to the nearest arc point. u is a unit
    // vector in the first quadrant, so th is in [0, HALF_PI].
    float th  = minimaxAtan(u.y, u.x);
    float a   = abs(dot(w, u) - r);
    // Offset of the fragment ALONG the tangent: zero when u came from wq, non-zero
    // only on the fallback, where it pushes the whole arc to one side. A LENGTH,
    // not an arclength, so the rate below does not scale it.
    float off = dot(w, vec2(-u.y, u.x));
    // Floored so the exact centre of curvature cannot divide by zero.
    float rho = max(length(w), ARC_FRAME_EPSILON);
    float lam = sqrt(rho * min(rho, r));
    return vec4(a, -lam * th - off, lam * (PIECES_HALF_PI - th) - off, r / lam);
}
// The direction arcTangentSegment develops about: the nearest arc point's.
vec2 arcTangentDirection(vec2 w) {
    vec2  wq = max(w, vec2(0.0));
    float ql = length(wq);
    return (ql > ARC_FRAME_EPSILON) ? wq / ql : ((w.x >= w.y) ? vec2(1.0, 0.0) : vec2(0.0, 1.0));
}
vec4 arcTangentSegment(vec2 w, float r) {
    return arcTangentSegmentAbout(w, r, arcTangentDirection(w));
}

// --- The glow coverage table's layout ----------------------------------
// One table per PIECE of the emitter, `tableLayout.x` texels across and four bands
// of GLOW_COVER_ROWS rows down. Band b holds straight b at its left and corner b at
// its right:
//
//   straight   `tableLayout.y` overhang columns, the straight's own `inner`
//              columns, `tableLayout.y` more: across, the fragment's projection
//              along the straight, uniform over the piece and rational past each
//              end; down, its distance a from the line, a / (a + kh).
//   corner     a guard texel, `tableLayout.z` overhang columns, the corner's own
//              `tableLayout.w` - inner columns, `tableLayout.z` more, a guard:
//              across, the fragment's direction from the arc's centre, uniform
//              over the arc's own quadrant, then on either side of it to the
//              diagonal behind the centre, where the two sides meet; down, its
//              distance from the centre, the arc's inside in the top half and
//              its outside in the bottom.
//
// THE LAYOUT IS A PARAMETER (`tableLayout`, the uniform uGlowCoverLayout): .x the
// table's width, .y a straight's overhang columns past each end, .z a corner's
// either side of its arc, and .w the columns a band's straight and corner share, .x
// - 2 - 2 .y - 2 .z. All whole columns, stored WITH the table (GlowCoverLayout), so
// the bake and every read take the same numbers.
//
// `inner`, how many of those shared columns a band's straight gets, is the uniform
// uGlowCoverSplit (.x the vertical straights' bands, .y the horizontal ones'), in
// proportion to the straight's and the arc's lengths. It comes from the CPU
// (NeonGeometry::GetGlowCoverSplit) because the bake and the read work in different
// units, and a split each rounded for itself could read a band from the wrong
// texels.
//
// EVERY FORWARD MAP IS A DIVISION. neon.frag computes one for up to eight pieces
// per fragment, and an atan or a log in them slows even a ring that skips every
// read. Do not put one back without re-timing a fully lit ring at scale 1.0. The
// bake inverts the maps, where cost does not matter.
//
// Each half is compiled only into the programs that call it, since this compiler
// builds every function in a source: neon.frag takes the forward half, the bake
// (NEON_GLOW_COVER_BAKE) the inverse, and the segment table's fill
// (NEON_GLOW_COVER_FILL) both.
//
// Notes: docs/design/source-notes.md, "The coverage table's layout, and why every
// read is a division".
#if !defined(NEON_GLOW_COVER_BAKE)
#define GLOW_COVER_FORWARD_MAPS
#endif
#if defined(NEON_GLOW_COVER_BAKE) || defined(NEON_GLOW_COVER_FILL)
#define GLOW_COVER_INVERSE_MAPS
#endif

// Which straight is which band, by the side of the rect in vPos it lies on.
// The vertical straights (x = -/+ halfSize.x) have length 2 * straight.y, the
// horizontal ones 2 * straight.x. Corner block b is in band b too.
#define GLOW_COVER_BAND_NEG_X  0
#define GLOW_COVER_BAND_POS_X  1
#define GLOW_COVER_BAND_NEG_Y  2
#define GLOW_COVER_BAND_POS_Y  3

// How far a corner's direction coordinate runs past each end of its arc: the
// arc is [0, 1] in it, and both sides reach the diagonal behind the centre at
// 1.5 past an end - 3/8 of a turn.
#define GLOW_COVER_CORNER_REACH 1.5

// Which corner block - and so which band - a corner's table is in: `signs` is
// the corner's quadrant in vPos, +-1 on each axis.
#ifdef GLOW_COVER_FORWARD_MAPS
int glowCoverCornerBlock(vec2 signs) {
    return (signs.x > 0.0 ? 1 : 0) + (signs.y > 0.0 ? 2 : 0);
}
#endif

// Band `band`'s straight interior columns, from uGlowCoverSplit.
float glowCoverInner(int band, vec2 split) {
    return (band < 2) ? split.x : split.y;
}

// A distance from the line as a row coordinate in [0, 1]: half the rows within one
// halo width, the rest out to the far field.
#ifdef GLOW_COVER_FORWARD_MAPS
float glowCoverDistanceRow(float a, float kh) {
    return a / (a + kh);
}
#endif
#ifdef GLOW_COVER_INVERSE_MAPS
float glowCoverRowDistance(float v, float kh) {
    return kh * v / (1.0 - v);
}
#endif

// Past a straight's end, `e` the distance past it: a column is kh / 4 at the end
// and the spacing grows in proportion to e beyond. Rational, not logarithmic.
#ifdef GLOW_COVER_FORWARD_MAPS
float glowCoverStraightOver(float e, float kh, vec4 tableLayout) {
    return e / (e + 0.25 * tableLayout.y * kh);
}
#endif
#ifdef GLOW_COVER_INVERSE_MAPS
float glowCoverStraightPast(float over, float kh, vec4 tableLayout) {
    return 0.25 * tableLayout.y * kh * over / (1.0 - over);
}
#endif

// A direction as a "diamond angle": monotone in the true angle and continuous
// all the way round, without an atan. The arc's own quadrant is [0, 1] - 0 at
// its +x end, 1 at +y - and the rest of the turn runs on from either end to
// -1.5 / 2.5, which are both the diagonal behind the centre. `w` need not be
// normalised; at the centre itself any direction is as good as another.
#ifdef GLOW_COVER_FORWARD_MAPS
float glowCoverDiamond(vec2 w) {
    float l = abs(w.x) + abs(w.y);
    float p = (l > 0.0) ? w.x / l : 1.0;
    return (w.y >= 0.0) ? 1.0 - p : ((p < -0.5) ? 3.0 + p : p - 1.0);
}
#endif
#ifdef GLOW_COVER_INVERSE_MAPS
vec2 glowCoverDiamondDirection(float d) {
    float q = (d < 0.0) ? d + 4.0 : d;
    float p = (q <= 2.0) ? 1.0 - q : q - 3.0;
    return normalize(vec2(p, ((q <= 2.0) ? 1.0 : -1.0) * (1.0 - abs(p))));
}
#endif

// Past a corner's end, `d` the diamond angle past it: half the columns spaced
// evenly to the diagonal behind the centre, which is what a fragment far from
// the corner needs, and half concentrated at the end, a column about kh / 4 of
// arc there, which is what one beside the arc needs.
#ifdef GLOW_COVER_FORWARD_MAPS
float glowCoverCornerOver(float d, float r, float kh, vec4 tableLayout) {
    float k = tableLayout.z * kh / (8.0 * max(r, 1e-30));
    float R = GLOW_COVER_CORNER_REACH;
    return 0.5 * d / R + 0.5 * d * (R + k) / (R * (d + k));
}
#endif
// Its inverse: A d + B d / (d + k) = t is a quadratic in d, solved by whichever
// form of its positive root does not cancel.
#ifdef GLOW_COVER_INVERSE_MAPS
float glowCoverCornerPast(float t, float r, float kh, vec4 tableLayout) {
    float k    = tableLayout.z * kh / (8.0 * max(r, 1e-30));
    float R    = GLOW_COVER_CORNER_REACH;
    float A    = 0.5 / R;
    float b    = A * k + 0.5 * (R + k) / R - t;
    float disc = sqrt(b * b + 4.0 * A * t * k);
    return (b >= 0.0) ? 2.0 * t * k / max(b + disc, 1e-30) : (disc - b) / (2.0 * A);
}
#endif

// Inside a corner's arc the coverage changes fast beside the arc and near the
// centre, and slowly between; a ratio of square roots spaces the rows finely at
// both ends. `rho` is the distance from the centre: 0 on the arc, 1 at the centre.
// Its inverse is closed form.
#ifdef GLOW_COVER_FORWARD_MAPS
float glowCoverInsideRow(float rho, float r) {
    float fromArc = sqrt(max(r - rho, 0.0));
    float fromCentre = sqrt(max(rho, 0.0));
    return fromArc / max(fromArc + fromCentre, 1e-30);
}
#endif
#ifdef GLOW_COVER_INVERSE_MAPS
float glowCoverInsideRadius(float v, float r) {
    return r * (1.0 - v) * (1.0 - v) / (v * v + (1.0 - v) * (1.0 - v));
}
#endif

// Texture coordinate of straight `band`'s coverage: `x` is the fragment's
// projection along it from its t1 end (haloSegment's), UNCLAMPED, `len` the
// straight's length, `a` the distance from its line, `kh` the halo width,
// `inner` glowCoverInner, `tableLayout` the table's. Clamped to the straight's own
// texels, since its corner's guard is the next one along. The inverse is
// glowCoverStraightAt.
#ifdef GLOW_COVER_FORWARD_MAPS
vec2 glowCoverStraightUV(int band, float x, float len, float a, float kh, float inner, vec4 tableLayout) {
    float over  = tableLayout.y * glowCoverStraightOver(max(-x, 0.0) + max(x - len, 0.0), kh, tableLayout);
    float along = (len > 0.0) ? clamp(x / len, 0.0, 1.0) : 0.5;
    float col   = tableLayout.y + inner * along + (x < 0.0 ? -over : over);
    col         = clamp(col, 0.5, 2.0 * tableLayout.y + inner - 0.5);
    float row   = clamp(glowCoverDistanceRow(a, kh) * float(GLOW_COVER_ROWS), 0.5, float(GLOW_COVER_ROWS) - 0.5);
    return vec2(col / tableLayout.x,
                (float(band * GLOW_COVER_ROWS) + row) / float(GLOW_COVER_HEIGHT));
}
#endif

// Texture coordinate of a corner's coverage: `w` is the fragment's offset from
// the arc centre in arcTangentSegment's frame, `block` from
// glowCoverCornerBlock, `inner` its band's straight's glowCoverInner,
// `tableLayout` the table's. The inverse is glowCoverCornerAt. The seam is the
// diagonal behind the centre, where the two overhangs meet; the guard column
// at each end of the block holds the other end's value, so a fetch is
// continuous across it.
#ifdef GLOW_COVER_FORWARD_MAPS
vec2 glowCoverCornerUV(int block, vec2 w, float r, float kh, float inner, vec4 tableLayout) {
    float arcCols = tableLayout.w - inner;
    float d       = glowCoverDiamond(w);
    float over    = tableLayout.z * glowCoverCornerOver(max(-d, 0.0) + max(d - 1.0, 0.0), r, kh, tableLayout);
    float col     = tableLayout.z + arcCols * clamp(d, 0.0, 1.0) + (d < 0.0 ? -over : over);
    float rho     = length(w);
    float side    = (rho >= r) ? glowCoverDistanceRow(rho - r, kh) : -glowCoverInsideRow(rho, r);
    float halfRows = 0.5 * float(GLOW_COVER_ROWS);
    float row     = clamp(halfRows * (1.0 + side), 0.5, float(GLOW_COVER_ROWS) - 0.5);
    return vec2((2.0 * tableLayout.y + inner + 1.0 + col) / tableLayout.x,
                (float(block * GLOW_COVER_ROWS) + row) / float(GLOW_COVER_HEIGHT));
}
#endif

// Inverse of glowCoverStraightUV for one texel: the projection `x` and the
// distance `a` its centre holds, from its column and row within the band.
#ifdef GLOW_COVER_INVERSE_MAPS
vec2 glowCoverStraightAt(float col, float row, float len, float kh, float inner, vec4 tableLayout) {
    float over = tableLayout.y;
    float x;
    if (col < over) {
        x = -glowCoverStraightPast((over - col) / over, kh, tableLayout);
    } else if (col > over + inner) {
        x = len + glowCoverStraightPast((col - over - inner) / over, kh, tableLayout);
    } else {
        x = (col - over) / max(inner, 1.0) * len;
    }
    return vec2(x, glowCoverRowDistance(row / float(GLOW_COVER_ROWS), kh));
}
#endif

// Inverse of glowCoverCornerUV for one texel: the offset `w` from the arc
// centre its centre holds, from its column within the corner's block (guards
// included, so 0 and the block's last are the guards) and its row.
#ifdef GLOW_COVER_INVERSE_MAPS
vec2 glowCoverCornerAt(float col, float row, float r, float kh, float inner, vec4 tableLayout) {
    float arcCols = tableLayout.w - inner;
    float over    = tableLayout.z;
    // Past the guard, the column is the same direction the other end's last
    // texel holds: the seam is one direction, approached from both sides.
    float cols    = arcCols + 2.0 * over;
    float c       = col - 1.0;
    c            -= cols * floor(c / cols);
    float d;
    if (c < over || c > over + arcCols) {
        float past = glowCoverCornerPast(((c < over) ? over - c : c - over - arcCols) / over, r, kh, tableLayout);
        d = (c < over) ? -past : 1.0 + past;
    } else {
        d = (c - over) / arcCols;
    }
    float halfRows = 0.5 * float(GLOW_COVER_ROWS);
    float rho = (row >= halfRows) ? r + glowCoverRowDistance((row - halfRows) / halfRows, kh)
                                  : glowCoverInsideRadius((halfRows - row) / halfRows, r);
    return rho * glowCoverDiamondDirection(d);
}
#endif

// Which texel of a table laid out as `tableLayout` and split as `split` the
// fragment at `fragCoord` is: its band, its row within the band (at the
// texel's centre), the band's straight interior columns, and the column its
// corner block starts at - left of it the band's straight, from it on its
// corner. The bake and the segment table's fill both decode a texel here, so
// the two cannot place one differently.
#ifdef GLOW_COVER_INVERSE_MAPS
void glowCoverTexel(vec2 fragCoord, vec2 split, vec4 tableLayout, out int band, out float row, out float inner,
                    out float splitColumn) {
    float y     = floor(fragCoord.y);
    band        = int(y) / GLOW_COVER_ROWS;
    row         = y - float(band * GLOW_COVER_ROWS) + 0.5;
    inner       = glowCoverInner(band, split);
    splitColumn = 2.0 * tableLayout.y + inner;
}
#endif

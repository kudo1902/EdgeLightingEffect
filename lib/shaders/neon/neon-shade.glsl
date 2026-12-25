// ---------------------------------------------------------------------------
// The neon's SHADING, everything up to the grade: neonShade, called once by
// neon.frag (pass 1b and the edge ring, which tone-map and mask what it returns)
// and by neon-field-bake.frag (which writes it as it is).
//
// Not a shader: it has no main(). Include after neon-common.glsl, neon-pieces.glsl,
// neon-sdf.glsl and neon-grade.glsl.
//
// The measurements behind these blocks are in docs/design/neon-frag-notes.md, one
// section per block, in this order.
// ---------------------------------------------------------------------------

// precision, vPos, uRectSize / uCornerRadius, the segment block and PI are in
// neon-common.glsl, which is included ahead of this file and by neon-gather.frag;
// the perimeter gather itself (gatherPerimeter) is neon-gather.frag's.

// ---------------------------------------------------------------------------
// Tuning constants
// ---------------------------------------------------------------------------

#define GLOW_SIDE_BOTH    0
#define GLOW_SIDE_INSIDE  1
#define GLOW_SIDE_OUTSIDE 2

// The other constants (FILAMENT_*, HALO_*, BLOOM_*, epsilons) are in
// renderer/neon/neon-tuning.h, shared with the C++ renderer.

// ---------------------------------------------------------------------------
// Uniforms
// ---------------------------------------------------------------------------

// Built into two program objects, one per target: pass 1b (at resolutionScale, into
// the reduced buffer) and the edge ring (at full resolution, onto the target). See
// NeonPrograms::EnsureGlowPrograms.
out vec4 fragColor;

// The per-rect values are in neon-common.glsl's RectBlock.

// The buffer's size over the viewport's: 1.0 for the edge ring,
// NeonConfig::resolutionScale for pass 1b.
//
// Every per-rect px value already arrives multiplied by it. This is for the px
// constants of neon-tuning.h, which are full-res: each use below converts its own.
// Forget one and that feather or gate changes width with the scale.
uniform float uResolutionScale;

// 1 for a pass the blit composites (pass 1b and its field bake), which leaves the
// one-sided cut and the cutoffs to the blit; 0 for the edge ring and its field
// bake, which apply both after the grade. Not a test of the scale: at 1.0 pass 1b
// still goes through the blit.
uniform int uBlitOwnsCut;

// The segment block (uSegmentCount, uSegments) is in neon-common.glsl - the
// gather branches on it too.

// Per-segment gradient atlas (RGBA8, CLAMP), one row per segment, head to tail.
// Read only when the segment has stops of its own (uSegments.w).
uniform sampler2D uSegmentLUT;

// Up to MAX_ARCS perimeter slices, each (start, length, intensity, flags); the
// flags are PackArcFlags's, below. Where arcs overlap, the one with the largest
// coverage x intensity wins. With uArcCount 0 the whole perimeter is dark.
layout(std140) uniform ArcBlock
{
    int  uArcCount;
    vec4 uArcs[MAX_ARCS];
};

// Per-arc gradient atlas (RGBA8, CLAMP), one row per arc, head to tail.
//
// filamentCover samples the row of EVERY arc covering a point, not only the
// winner's, so no row may be left stale: SpanAtlasLUT::Bake clears the whole atlas
// on every bake.
uniform sampler2D uArcLUT;

// The colour ring: a 1-row 2D texture (REPEAT), since GLES 3.0 has no sampler1D.
uniform sampler2D uGradientLUT;

// The glow coverage table (neon-glow-cover.frag): per piece of the emitter and
// fragment position round it, how lit the piece is as the halo and the bloom see
// it, encoded c / (1 + c). Laid out in neon-pieces.glsl.
uniform sampler2D uGlowCover;

// The gather's own inputs are neon-gather.frag's alone.

// The gather's results (neon-gather.frag), read back bilinearly from its coarse
// grid: Lorentzian-weighted means whose kernel is never narrower than kc, so they
// survive it.
//
// Attachments 0 and 1 (uGatherSeg read only with segments). The buffer covers a
// region (GetBufferRegion), mapped from vPos by an affine uv map.
uniform sampler2D uGather;
uniform sampler2D uGatherSeg;
uniform vec2      uGatherUVScale;
uniform vec2      uGatherUVOffset;

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

// sdRoundBox and the band boundaries are in neon-sdf.glsl, the tone map in
// neon-grade.glsl.

// --- Finite-segment halo / bloom ---------------------------------------
// The halo and bloom kernels integrated along a STRAIGHT SEGMENT: `a` the
// perpendicular distance to its line, t1 / t2 its endpoints along it from the
// fragment's foot. As t1 -> -inf, t2 -> +inf they reduce to the infinite-line forms
// HALO_NORM_FACTOR / BLOOM_NORM_FACTOR were calibrated against.
float haloSegment(float a, float t1, float t2, float k) {
    float c2 = a * a + k * k;
    return k * k / c2 * (t2 / sqrt(c2 + t2 * t2) - t1 / sqrt(c2 + t1 * t1));
}
// ONE atan, not the difference of two: atan(c * (t2 - t1), c^2 + t1 * t2) is
// exactly the angle the segment subtends (c > 0 and t2 >= t1 keep it in [0, PI]).
// The costliest term in the shader; minimaxAtan (neon-pieces.glsl) rather than the
// driver's, which is slower.
float bloomSegment(float a, float t1, float t2, float k) {
    float c = sqrt(a * a + k * k);
    return k / c * minimaxAtan(c * (t2 - t1), c * c + t1 * t2);
}

// The bloom's 1/a tail, pedestal-subtracted so it reaches zero at `reach`. Each
// edge has its OWN pedestal, the same segment evaluated at `reach`; an
// infinite-line one over-subtracts a finite segment. The two edges of a pair span
// the same t1 / t2, so neonShade computes each pair's pedestal once.
//
// Skipped past `reach`, where it is exactly zero. Before it, the bloom fades out
// from `fadeLo`: the end fade in neonShade.
float bloomSegmentPedestalled(float a, float t1, float t2, float k, float reach, float pedestal, float fadeLo) {
    return (a < reach) ? max(bloomSegment(a, t1, t2, k) - pedestal, 0.0) * (1.0 - smoothstep(fadeLo, reach, a)) : 0.0;
}

// --- Corner arcs, developed onto their tangent -------------------------
// arcTangentSegment is in neon-pieces.glsl: the coverage bake develops a corner
// along the same line, so the two share one copy.

// --- The outline's pieces, for the filament -----------------------------
// Eight PIECES in CW order - 0 top, 1 top-right, 2 right, 3 bottom-right, 4 bottom,
// 5 bottom-left, 6 left, 7 top-left (+y the top edge): four straights between the
// tangent points and four quarter arcs, as the halo and bloom are summed over. A
// point on a piece is its progress u in [0, 1] along it, CW.

// The perimeter position t in [0, 1] of the point a fraction u along piece `seg`.
// Matches the CPU's GeometryUtils::GetPointOnRectangle for both windings (uWinding
// 0 / 1): CCW runs the same pieces with mirrored progress.
float perimeterAt(int seg, float u) {
    float r      = clamp(uCornerRadius, 0.0, min(uRectSize.x, uRectSize.y) * 0.5);
    float ws     = uRectSize.x - 2.0 * r;
    float hs     = uRectSize.y - 2.0 * r;
    float arcLen = PI * r * 0.5;
    float peri   = 2.0 * ws + 2.0 * hs + 4.0 * arcLen;

    float base;
    float len;
    if (uWinding == 0)
    {
        // Segment starts (cumulative) in CW order: top, TR, right, BR, bottom,
        // BL, left, TL.
        switch (seg)
        {
        case 0: base = 0.0;                                   len = ws;     break;
        case 1: base = ws;                                    len = arcLen; break;
        case 2: base = ws + arcLen;                           len = hs;     break;
        case 3: base = ws + arcLen + hs;                      len = arcLen; break;
        case 4: base = ws + 2.0 * arcLen + hs;                len = ws;     break;
        case 5: base = ws + 2.0 * arcLen + hs + ws;           len = arcLen; break;
        case 6: base = ws + 3.0 * arcLen + hs + ws;           len = hs;     break;
        default: base = peri - arcLen;                        len = arcLen; break;
        }
        return (base + len * u) / peri;
    }

    // Segment starts in CCW order: left, BL, bottom, BR, right, TR, top, TL.
    switch (seg)
    {
    case 0: base = 2.0 * hs + 3.0 * arcLen + ws;              len = ws;     break;
    case 1: base = 2.0 * hs + 2.0 * arcLen + ws;              len = arcLen; break;
    case 2: base = hs + 2.0 * arcLen + ws;                    len = hs;     break;
    case 3: base = hs + arcLen + ws;                          len = arcLen; break;
    case 4: base = hs + arcLen;                               len = ws;     break;
    case 5: base = hs;                                        len = arcLen; break;
    case 6: base = 0.0;                                       len = hs;     break;
    default: base = 2.0 * hs + 3.0 * arcLen + 2.0 * ws;       len = arcLen; break;
    }
    return (base + len * (1.0 - u)) / peri;
}

// The distance from p to piece `seg` and, in `u`, that piece's OWN nearest point.
// -1.0 where the filament takes nothing from the piece: one `reach` or more away; a
// straight of zero length or a corner of radius 0; or p outside a corner's quarter,
// where the nearest point is the end it shares with a straight that already carries
// it.
float filamentPieceDistance(int seg, vec2 p, float reach, out float u) {
    float halfW  = uRectSize.x * 0.5;
    float halfH  = uRectSize.y * 0.5;
    float r      = clamp(uCornerRadius, 0.0, min(halfW, halfH));
    float halfWs = halfW - r;
    float halfHs = halfH - r;
    float ws     = uRectSize.x - 2.0 * r;
    float hs     = uRectSize.y - 2.0 * r;
    u = 0.0;

    float dist;
    if (seg == 0 || seg == 4)
    {
        // Top edge left to right, bottom edge right to left.
        if (ws <= 0.0) return -1.0;
        float x = clamp(p.x, -halfWs, halfWs);
        dist    = length(p - vec2(x, (seg == 0) ? halfH : -halfH));
        u       = (seg == 0) ? (x + halfWs) / ws : (halfWs - x) / ws;
    }
    else if (seg == 2 || seg == 6)
    {
        // Right edge top to bottom, left edge bottom to top.
        if (hs <= 0.0) return -1.0;
        float y = clamp(p.y, -halfHs, halfHs);
        dist    = length(p - vec2((seg == 2) ? halfW : -halfW, y));
        u       = (seg == 2) ? (halfHs - y) / hs : (y + halfHs) / hs;
    }
    else
    {
        // Corner arc. The angle of the offset from its centre (radius r) gives
        // the fraction across the quarter, and is needed only within reach.
        if (r <= 0.0) return -1.0;
        vec2 sg = vec2((seg == 1 || seg == 3) ? 1.0 : -1.0, (seg == 1 || seg == 7) ? 1.0 : -1.0);
        vec2 w  = p - sg * vec2(halfWs, halfHs);
        if (w.x * sg.x <= 0.0 || w.y * sg.y <= 0.0) return -1.0;
        dist = abs(length(w) - r);
        if (dist >= reach) return -1.0;
        float th = atan(w.y, w.x);
        if (seg == 1)
        {
            u = (HALF_PI - th) / HALF_PI;                // top-right: theta 0..pi/2
        }
        else if (seg == 3)
        {
            u = -th / HALF_PI;                           // bottom-right: theta -pi/2..0
        }
        else if (seg == 5)
        {
            if (th > 0.0) th -= TWO_PI;                  // atan2 hands the left tangency back as +pi
            u = (-HALF_PI - th) / HALF_PI;               // bottom-left: theta -pi/2..-pi
        }
        else
        {
            u = (PI - th) / HALF_PI;                     // top-left: theta pi/2..pi
        }
    }
    return (dist < reach) ? dist : -1.0;
}


// uArcs[].w, packed on the CPU by PackArcFlags:
//   bit 0 (1)        - the arc has its own colour stops (row `a` of uArcLUT)
//   2 * q, q 0..255  - how far another arc abuts its START (255 = it covers the
//                      perimeter immediately before it, 0 = free)
//   512 * q          - the same for its END
// The abutment picks each endpoint's feather direction in arcCoverContinuous (0
// inward, 1 outward, sliding between). Integers below 2^17, exact in a float.
bool arcHasStops(float flags)  { return mod(flags, 2.0) >= 0.5; }
float arcTailAbut(float flags) { return mod(floor(flags * 0.5), 256.0) / 255.0; }
float arcHeadAbut(float flags) { return floor(flags / 512.0) / 255.0; }

// Continuous [0, 1] coverage of a point for the arc [start, start + length].
// Feathered PER ENDPOINT, from the abut flags in uArcs[].w:
//
//   FREE endpoint     -> ramp INWARD: exactly 0 at the endpoint, so nothing
//                        outside the arc is lit.
//   ABUTTING endpoint -> ramp OUTWARD into the neighbour: 1 at the endpoint, so
//                        max() over two arcs hands over with no notch.
//
// Both are needed: inward everywhere notches the seam between tiling arcs, and
// outward at a free endpoint lights a whole quadrant outside a sharp corner.
// Feather widths are perimeter fractions.
float arcCoverContinuous(float sPos, float start, float length, float fHead, float fTail,
                         float tailAbut, float headAbut) {
    if (length >= 1.0 - 1e-6) return 1.0;   // full coverage
    if (length <= 1e-6)       return 0.0;   // empty
    float rel = sPos - start;
    rel -= floor(rel);                       // wrap to [0, 1): distance past start
    // An outward tail ramp reaches BEHIND the start, so points there need a small
    // negative rel rather than one wrapped up near 1. The gap between the arc's
    // head and its start is split at its middle. An inward tail never reads rel <
    // 0.
    if (tailAbut > 0.0 && rel > 0.5 * (1.0 + length)) { rel -= 1.0; }
    // Capped at a share of the arc's own length: the widths are a fixed px span, so
    // on a small rect a short arc's two ramps would overlap and dim its peak.
    float cap    = length * ARC_FEATHER_MAX_SHARE;
    float fH     = min(fHead, cap);
    float fT     = min(fTail, cap);
    // Tail: inward ramps 0 -> 1 over [start, start + fT]; outward ramps over
    // [start - fT, start], reaching 1 AT the start.
    float tailIn = smoothstep(-tailAbut * fT, (1.0 - tailAbut) * fT, rel);
    // Head: inward falls 1 -> 0 over [end - fH, end]; outward holds 1 to the
    // end and falls over [end, end + fH].
    float headIn = 1.0 - smoothstep(length - (1.0 - headAbut) * fH, length + headAbut * fH, rel);
    return tailIn * headIn;
}

// The filament's generalized-Gaussian core at distance `a` from the line,
// pedestal-subtracted to reach exactly 0 at its reach - see neonShade.
float filamentCore(float a, float sigma, float N, float corePed) {
    float c = exp2(-pow(a / sigma, N));
    return max(c - corePed, 0.0) / max(1.0 - corePed, 1e-6);
}

// The filament's two magnitudes at perimeter position sPos: .x the arcs' coverage x
// intensity x stop alpha, .y the segments' boost x bell x stop alpha times their
// sharp gate. Called from ONE place, so it is inlined once.
vec2 filamentCover(float sPos, float headF, float tailF) {
    // Colour-stop ALPHA scales the magnitude, POINTWISE: folded into `col` it would
    // cancel, and gathered it would be a mean over the ring. The glow does not see
    // it. Under uPerimeterUnread the ring is opaque at every texel, so the read
    // would return the 1.0 it starts at.
    float baseAlphaPt = 1.0;
    if (uPerimeterUnread == 0)
    {
        baseAlphaPt = textureLod(uGradientLUT, vec2(sPos - uHuePhase, 0.5), 0.0).a;
    }
    // Winner-take-all across arcs, per-arc intensity folded in: `col` is a unit
    // hue, so this is the only way intensity reaches the filament. Arcs that abut
    // each reach a full 1.0 at the seam, so the max has no notch there.
    float emitCover = 0.0;
    for (int a = 0; a < uArcCount; a++) {
        vec4 arc = uArcs[a];
        if (arc.z <= 0.0) continue;                       // dark arc: no filament
        float c = arcCoverContinuous(sPos, arc.x, arc.y, headF, tailF,
                                     arcTailAbut(arc.w), arcHeadAbut(arc.w));
        if (c <= 0.0) continue;                           // does not reach here
        // Each arc's alpha, from the LUT and coordinate its colour came from:
        // arc-local with stops of its own, perimeter space otherwise.
        float aA;
        if (arcHasStops(arc.w)) {
            // NO hue term: uArc is the arc's OWN head-to-tail coordinate, so there
            // is nothing to rotate.
            //
            // Wrapped as arcCoverContinuous wraps its rel, with the same midpoint
            // split: an arc may straddle the seam, and a point behind the start
            // clamps to the head colour.
            float rowY = (float(a) + 0.5) / float(MAX_ARCS);
            float rel  = sPos - arc.x;
            rel       -= floor(rel);                       // wrap to [0, 1)
            if (rel > 0.5 * (1.0 + arc.y)) { rel -= 1.0; } // behind the start, not past the head
            float uArc = rel / max(arc.y, 1e-4);
            aA         = textureLod(uArcLUT, vec2(uArc, rowY), 0.0).a;
        } else {
            aA = baseAlphaPt;
        }
        emitCover = max(emitCover, c * arc.z * aA);
    }

    // The segments' whole magnitude: boost x bell, from the analytic gaussian, so
    // the gather's samples cannot step it. Segments emit where no arc covers, so
    // they carry a filament, halo and bloom of their own.
    float segCoverPt = 0.0;
    for (int s = 0; s < uSegmentCount; s++) {
        vec4  seg = uSegments[s];
        float rel = sPos - seg.x;
        rel      -= floor(rel + 0.5);                     // wrap to [-0.5, 0.5]
        float e   = rel * seg.y;
        // Per-segment alpha, pointwise. A segment with no stops takes the base
        // gradient's alpha, as it takes its colour.
        float sA;
        if (seg.w > 0.5) {
            float tLocal = clamp(0.5 + e * 0.5, 0.0, 1.0);
            float rowY   = (float(s) + 0.5) / float(MAX_SEGMENT_BOOSTS);
            sA           = textureLod(uSegmentLUT, vec2(tLocal, rowY), 0.0).a;
        } else {
            sA = baseAlphaPt;
        }
        segCoverPt += seg.z * exp(-e * e) * sA;
    }

    // The segments' SHARP gate, maxed with emitCover. segCoverPt stays unclamped in
    // the product on purpose: a boost above 1 must still brighten.
    float filamentGate = max(smoothstep(0.5, 1.0, min(segCoverPt, 1.0)), emitCover);
    return vec2(emitCover, segCoverPt * filamentGate);
}

// A piece whose own halo plus bloom at this fragment is below this, in linear
// light, keeps the gathered coverage: the difference is well under one 8-bit level
// (the grade maps 1e-3 to about 1/255). Most pieces are this faint at most
// fragments.
const float GLOW_PIECE_MIN = 1e-4;

// The segment's glow magnitude from one (arc, segment) coverage pair: its coverage
// times a soft gate, maxed with the arc's so a segment on a lit arc keeps the arc's
// reach.
float segmentGlow(vec2 cover) {
    return cover.y * max(cover.x, min(cover.y, 1.0));
}

// How lit one piece is as its own halo and bloom see it: arc coverage x intensity
// (.r halo, .g bloom) and segment boost x bell (.b halo, .a bloom), at the
// coordinate glowCoverStraightUV / glowCoverCornerUV give.
//
// Without segments the table may have two channels, and a two-channel texture
// samples .a as 1, which the decode would turn into 1024: hence the zeroing.
vec4 glowCoverAt(vec2 uv) {
    vec4 e = textureLod(uGlowCover, uv, 0.0);
    e.ba = (uSegmentCount > 0) ? e.ba : vec2(0.0);
    return e / max(1.0 - e, vec4(1.0 / 1024.0));
}

// Scales ONE PIECE's halo and bloom by that piece's OWN coverage rather than the
// gathered mean. The exact term is INTEGRAL cover(s) K(|p - P(s)|) ds over the
// piece; the table holds its ratio to INTEGRAL K over the same piece, so times the
// piece's own halo or bloom it is exact, and continuous across the medial axis.
//
// Applied as a CORRECTION: each piece adds to `fix` = (halo arc, halo segment,
// bloom arc, bloom segment) only the difference its own coverage makes. Keep what
// runs here small: code in this function slows every scene through the program's
// register use, whether or not the piece is skipped.
//
// `haloWeight` / `bloomWeight` are the piece's halo and bloom as they reach the
// output, for the GLOW_PIECE_MIN test; the caller zeroes both on a ring lit
// uniformly. `gatheredSeg` is segmentGlow(gathered).
void addPieceGlowFix(inout vec4 fix, vec2 uv, vec2 gathered, float gatheredSeg, float h, float b) {
    vec4 cover  = glowCoverAt(uv);
    vec2 coverH = cover.rb;
    vec2 coverB = cover.ga;
    fix += vec4((coverH.x - gathered.x) * h, (segmentGlow(coverH) - gatheredSeg) * h,
                (coverB.x - gathered.x) * b, (segmentGlow(coverB) - gatheredSeg) * b);
}

// A straight: `band` which one (GLOW_COVER_BAND_*), `x` the fragment's
// projection along it from its t1 end, unclamped, `len` its length, `a` its
// distance from the line.
void addStraightGlowFix(inout vec4 fix, int band, float x, float len, float a, float kh,
                        vec2 gathered, float gatheredSeg, float h, float b, float haloWeight, float bloomWeight) {
    if (haloWeight + bloomWeight <= GLOW_PIECE_MIN) {
        return;
    }
    addPieceGlowFix(fix, glowCoverStraightUV(band, x, len, a, kh, glowCoverInner(band, uGlowCoverSplit), uGlowCoverLayout),
                    gathered, gatheredSeg, h, b);
}

// A corner: `signs` its quadrant in vPos, `w` the fragment's offset from its
// centre in arcTangentSegment's frame.
void addCornerGlowFix(inout vec4 fix, vec2 signs, vec2 w, float kh, vec2 gathered, float gatheredSeg,
                      float h, float b, float haloWeight, float bloomWeight) {
    if (haloWeight + bloomWeight <= GLOW_PIECE_MIN) {
        return;
    }
    int block = glowCoverCornerBlock(signs);
    addPieceGlowFix(fix, glowCoverCornerUV(block, w, uCornerRadius, kh, glowCoverInner(block, uGlowCoverSplit),
                                           uGlowCoverLayout),
                    gathered, gatheredSeg, h, b);
}

// One corner arc, start to finish: developed onto its tangent (arcTangentSegment),
// its halo and its bloom against the arcs' shared `pedestal` added to `sum` (halo,
// bloom), and its own coverage correction.
//
// ONE ARC AT A TIME, AND THAT IS LOAD-BEARING: developing all four first keeps
// sixteen floats live across the block and slows every scene, sharp-cornered ones
// included. Keep the four calls whole.
//
// SKIPPED, whole, past uCornerSkip from the arc's circle, where
// NeonGeometry::GetCornerSkip proves the bloom is 0 and the halo under a quarter of
// half an 8-bit level. The concave side, length(w) < r, is never skipped. Change
// the halo or bloom terms and GlowBoundTerms has to follow.
//
// `bloomFade` is the bloom's end fade: its start on the concave side, on the convex
// side, and `reach`, taken against the developed distance c.x.
void addCornerPiece(inout vec2 sum, inout vec4 fix, vec2 signs, vec2 w, float kh, float bw, float pedestal,
                    vec3 bloomFade, vec2 gathered, float gatheredSeg, float haloW, float bloomW) {
    if (length(w) - uCornerRadius >= uCornerSkip) {
        return;
    }
    vec2  u = arcTangentDirection(w);
    vec4  c = arcTangentSegmentAbout(w, uCornerRadius, u);
    float h = haloSegment(c.x, c.y, c.z, kh) * c.w;
    float fadeLo = (dot(w, u) >= uCornerRadius) ? bloomFade.y : bloomFade.x;
    float b = max(bloomSegment(c.x, c.y, c.z, bw) * c.w - pedestal, 0.0) *
              (1.0 - smoothstep(fadeLo, bloomFade.z, c.x));
    sum += vec2(h, b);
    addCornerGlowFix(fix, signs, w, kh, gathered, gatheredSeg, h, b, haloW * h, bloomW * b);
}



// ---------------------------------------------------------------------------

// What the masks below the grade need (neon.frag's main), computed at the top of
// neonShade, above every discard.
struct NeonEdge {
    float d;        ///< The fragment's rounded-box distance (sdRoundBox).
    float sideBack; ///< How far the cut's ramp reaches back across the line.
    float sideSoft; ///< The cut's total feather, floored at one destination pixel.
    float inHalf;   ///< Half the inside cutoff's floored ramp.
    float outHalf;  ///< Half the outside cutoff's floored ramp.
    float dIn;      ///< Signed distance past the inside cutoff's midpoint.
    float dOut;     ///< Signed distance within the outside cutoff's midpoint.
};

// The shading up to the grade: the PRE-tone-map result, premultiplied, and in
// @p edge what the masks below the grade need. @p fieldBake puts the arc hue on red
// alone and the segment hue on green alone. Pass a constant, so each program
// compiles one branch.
vec3 neonShade(bool fieldBake, out NeonEdge edge) {
    vec2  halfSize = uRectSize * 0.5;
    float d  = sdRoundBox(vPos, halfSize, uCornerRadius);
    float ad = abs(d);

    // The far exterior and interior are culled on the CPU, by the quad
    // (NeonInputs::SetupGeometry): its bounds are conservative by a few px, and the
    // discards below place the edge exactly.
    //
    // One DESTINATION pixel in this shader's units: sdRoundBoxFwidth is one buffer
    // pixel, and uResolutionScale converts it to the full-res pixel the opaque fill
    // registers with. Taken above every discard, because a derivative downstream of
    // non-uniform control flow is undefined. The only derivative here; keep any
    // other at the top too.
    float sideAA = max(sdRoundBoxFwidth(vPos, halfSize, uCornerRadius) * uResolutionScale, 1e-6);

    // TOTAL feather width of the one-sided cut, floored at that pixel, which is
    // what antialiases it. It works only because the ramp is applied BELOW the tone
    // map, as coverage.
    float sideSoft = max(uGlowSideSoftness, sideAA);

    // How far the ramp reaches back across the line: half a pixel, as far as the
    // fill's box filter does (black-rect.frag). The cut is ANCHORED at the line and
    // feathers INTO the lit side.
    //
    // THE RING ONLY. For pass 1b the blit applies the cut, and what is left here is
    // the cull, BLIT_SIDE_GUARD_PX past the cut so the blit has lit texels to
    // rebuild the boundary from.
    bool  blitOwnsCut = (uBlitOwnsCut != 0);
    float sideBack = 0.5 * sideAA;
    float sideCull = blitOwnsCut ? BLIT_SIDE_GUARD_PX : sideBack;
    // The FIELD BAKE makes no cull, neither this one nor the cutoffs' below: it
    // draws through a projection of its own, so its vPos differs from pass 1b's in
    // the last bits, and a boundary texel it culled that the composite kept would
    // read 0 where pass 1b is lit. The composite, which draws the frame's own grid,
    // makes every cull (neon-field.frag, neon-ring-field.frag).
#ifdef NEON_NO_CULL
    // A batched ring sums other rects' light, so no fragment of it may be
    // discarded; it zeroes this rect's own term where its mask is 0 instead.
    bool cull = false;
#else
    bool cull = !fieldBake;
#endif
    // Deliberately NOT mirrored in neon-gather.frag - see the note at its top.
    if (cull && uGlowSide == GLOW_SIDE_INSIDE  && d >  sideCull) discard;
    if (cull && uGlowSide == GLOW_SIDE_OUTSIDE && d < -sideCull) discard;

    // The hard cutoffs. The band is [-uInsideCutoff, +uOutsideCutoff]; each side's
    // feather STARTS at its boundary and runs its softness beyond, and anything
    // past the feather is culled. Disabled sides arrive as a huge sentinel and
    // no-op.
    //
    // The floor is one DESTINATION pixel: without it a cutoff is a staircase
    // wherever the boundary curves. For pass 1b it only places the discards, which
    // have to agree with the blit's ramp.
    float softFloor = sideAA;
    float inSoft  = max(uInsideCutoffSoftness,  softFloor);
    float outSoft = max(uOutsideCutoffSoftness, softFloor);

    // Halved because each ramp is centred on its fade's midpoint and smoothstep(-w,
    // w, x) spans 2w.
    float inHalf  = 0.5 * inSoft;
    float outHalf = 0.5 * outSoft;

    // Each fade's MIDPOINT, softness/2 past the cutoff. Below the floor the ramp
    // stays centred on the requested fade, so at softness 0 the edge's 50% point is
    // the cutoff itself at every resolution scale.
    float inMid  = uInsideCutoff  + 0.5 * max(uInsideCutoffSoftness,  0.0);
    float outMid = uOutsideCutoff + 0.5 * max(uOutsideCutoffSoftness, 0.0);

    // Measured against the offset rect, so a cornerRadius-0 band keeps square
    // corners.
    //
    // A cutoff on the side glowSide already culls is NEUTRALISED: handed the huge
    // distance a disabled one gets. Left live it eats the blit's guard band, a dark
    // seam. NeonInputs::SetupGeometry mirrors this for the quad's hole.
    float dOut;
    float dIn;
    if (uGlowSide == GLOW_SIDE_INSIDE)
    {
        dOut = -CUTOFF_NEUTRALISED;
    }
    else
    {
        dOut = bandOuterDistance(vPos, d, halfSize, uCornerRadius, outMid);
    }
    if (uGlowSide == GLOW_SIDE_OUTSIDE)
    {
        dIn = CUTOFF_NEUTRALISED;
    }
    else
    {
        dIn = bandInnerDistance(d, inMid);
    }
    // For pass 1b the blit rebuilds each boundary from the texels around it, so the
    // cull runs BLIT_CUTOFF_GUARD_PX past the end of the ramp. 0 for the ring.
    float cutGuard = blitOwnsCut ? BLIT_CUTOFF_GUARD_PX : 0.0;
    if (cull && dOut >  outHalf + cutGuard ) discard;
    if (cull && dIn  < -(inHalf + cutGuard)) discard;

    // --- Filament -----------------------------------------------------
    // Generalized-Gaussian profile: core(ad) = exp(-ln(2) * (ad / sigma)^N), sigma
    // the half-brightness radius, N = 2 * uFilamentFalloff (0.5 Laplace, 1.0
    // Gaussian - the default, 2.0 flatter top, 5.0 near-rectangular). Exactly 1.0
    // at ad = 0. lineGate fades it in from lineWidth 0 ("no line") to twice
    // FILAMENT_MIN_HALF_WIDTH, a full-res constant converted first.
    float minHalf   = FILAMENT_MIN_HALF_WIDTH * uResolutionScale;
    float halfWidth = uLineWidth * 0.5;
    // Generalized-Gaussian exponent, needed before the sampling floor below
    // because that floor depends on the profile's SHAPE, not only its width.
    float N         = 2.0 * max(uFilamentFalloff, 1e-3);
    // Two floors, in different spaces on purpose. minHalf is the STATED width's,
    // converted like every full-res constant. `nyquist` is the SAMPLING floor, in
    // BUFFER px and NOT converted: a filament the reduced buffer cannot sample does
    // not survive the blit.
    //
    // It solves core() for the sigma that leaves the profile at
    // FILAMENT_NYQUIST_MIN_SHARE of its peak FILAMENT_NYQUIST_SAMPLE_PX out. Off at
    // 1.0, where the filament keeps the width it was asked for.
    // NeonInputs::SetupGeometry mirrors both the expression and the gate. See
    // docs/design/corner-crease-and-filament-nyquist.md section 2.8.
    float nyquist   = (uResolutionScale < 1.0)
                        ? FILAMENT_NYQUIST_SAMPLE_PX /
                          pow(log2(1.0 / FILAMENT_NYQUIST_MIN_SHARE),
                              min(1.0 / N, FILAMENT_EXP_MAX))
                        : 0.0;
    float sigma     = max(max(halfWidth, max(minHalf, 1e-3)), nyquist);

    // Filament reach, in sigmas, for THIS falloff - see neon-tuning.h. Also
    // sizes the draw quad CPU-side; the two must stay in step.
    float reachSigmas = clamp(pow(log2(FILAMENT_GAIN / FILAMENT_CUTOFF),
                                  min(1.0 / N, FILAMENT_EXP_MAX)),
                              FILAMENT_REACH_MIN_SIGMAS, FILAMENT_REACH_MAX_SIGMAS);
    // Pedestal-subtracted so the core reaches exactly zero at that reach,
    // renormalised to peak at 1.0 (filamentCore). Invisible at the default falloff;
    // where MAX_SIGMAS clamps a soft one, this is what ends the glow smoothly and
    // alike on both sides.
    float corePed   = exp2(-pow(reachSigmas, N));
    // At the fragment's distance from the outline, so from its NEAREST piece: the
    // filament where the ring reads one coverage, and the test for whether any
    // piece reaches this fragment.
    float core      = filamentCore(ad, sigma, N, corePed);
    float lineGate  = clamp(uLineWidth / max(minHalf * 2.0, 1e-3), 0.0, 1.0);

    // Perimeter in px: converts the arc feathers below to perimeter fractions. The
    // gather sizes its colour kernel from the same function.
    float peri = rectPerimeter();

    // --- Kernel widths ------------------------------------------------
    // The EMISSION widths: raw glowRadius, no floor. The halo and bloom are closed
    // forms, so they cannot bead however far apart the gather's samples are. The
    // COLOUR kernel, kc, is a fraction of the perimeter and is neon-gather.frag's:
    // a wide glow must not desaturate the ring.
    float kh  = max(uGlowRadius,                       EMISSION_MIN_WIDTH);
    float bw  = max(uGlowRadius * BLOOM_REACH_TO_GLOW, EMISSION_MIN_WIDTH);

    // --- Colour gather -----------------------------------------------------
    // The gather's four results, read back: the base and segment hues, each of unit
    // magnitude, and the two mean coverages that scale the glow.
    //
    // textureLod at level 0, not texture(): the discards above make control flow
    // non-uniform here. The coverages are stored as c / (1 + c) (neon-gather.frag)
    // and decoded after the bilinear read; the two sides change together.
    vec2  gatherUV          = vPos * uGatherUVScale + uGatherUVOffset;
    vec4  gather0           = textureLod(uGather, gatherUV, 0.0);
    vec3  col               = gather0.rgb;
    float emitCoverGathered = gather0.a / max(1.0 - gather0.a, 1.0 / 255.0);
    vec3  segColHue         = vec3(0.0);
    float segCoverGathered  = 0.0;
    if (uSegmentCount > 0) {
        vec4 gather1     = textureLod(uGatherSeg, gatherUV, 0.0);
        segColHue        = gather1.rgb;
        segCoverGathered = gather1.a / max(1.0 - gather1.a, 1.0 / 255.0);
    }
    if (fieldBake) {
        // The output is linear in the two hues before the tone map - col * Fa +
        // segColHue * Fs - so with the arc hue on red alone and the segment hue on
        // green alone, .r computes Fa and .g computes Fs in one draw. Without
        // segments .g is 0 and the R16F field drops it.
        col = vec3(1.0, 0.0, 0.0);
        if (uSegmentCount > 0) {
            segColHue = vec3(0.0, 1.0, 0.0);
        }
    }

    // --- Filament coverage, read at each piece's own nearest point -------
    // Everything in this block feeds ONE term, `filament`, and `core` is exactly 0
    // past the filament's reach, so off the line - most of the quad - none of it is
    // computed. A reader of any of it outside the filament has to move out of this
    // gate. The LUT reads are explicit-LOD: they sit in non-uniform control flow.
    //
    // In EVERY pass, pass 1b included, though the blit never shows those texels:
    // the reduced buffer is the neon's shared buffer, and its readers do not see
    // the edge ring, so it has to hold the line.
    bool filamentLit = core > 0.0 && lineGate > 0.0;
    // Inward feathers, px to perimeter fractions. `peri` is in SCALED px and the
    // two constants are full-res, hence the conversion.
    float headF  = HEAD_FEATHER_PX * uResolutionScale / peri;
    float tailF  = TAIL_FEATHER_PX * uResolutionScale / peri;
    // The filament as a MAX OVER THE OUTLINE'S PIECES: each piece within reach
    // lights this fragment with its core at the fragment's distance from IT, times
    // the coverage at ITS nearest point. Not one read at the fragment's nearest
    // perimeter point: that jumps across the medial axis and cuts the line along a
    // corner's diagonal wherever an arc ends there. A max, not a sum, so a ring lit
    // uniformly is unchanged.
    //
    // .x the arcs' magnitude and .y the segments', each with its core folded in, so
    // the output stays linear in the two hues (the field's factorisation). Under
    // uPerimeterUnread the loop runs once, at the fragment's own distance, with
    // `core` applied after. The step comes from the data so that the loop is not
    // unrolled into eight copies of filamentCover; a sharp rect skips its corners.
    vec2  filament  = vec2(0.0);
    bool  perPiece  = uPerimeterUnread == 0;
    float filReach  = sigma * reachSigmas;
    int   pieceStep = !perPiece ? 8 : ((uCornerRadius > 0.0) ? 1 : 2);
    int   pieceEnd  = filamentLit ? 8 : 0;
    for (int piece = 0; piece < pieceEnd; piece += pieceStep) {
        float sPos  = 0.0;
        float pCore = 1.0;
        if (perPiece) {
            float u;
            float dist = filamentPieceDistance(piece, vPos, filReach, u);
            if (dist < 0.0) continue;
            pCore = filamentCore(dist, sigma, N, corePed);
            if (pCore <= 0.0) continue;
            sPos = perimeterAt(piece, u);
        }
        filament = max(filament, pCore * filamentCover(sPos, headF, tailF));
    }
    float filamentCoreAt = perPiece ? 1.0 : core;

    // --- GLOW coverage: the same two magnitudes, GATHERED ------------------
    // The halo and bloom integrate over the WHOLE emitter, so their coverage is the
    // gather's mean over it, not the nearest point's, which jumps across the medial
    // axis and creases there. Exactly 1.0 on a fully lit ring.
    //
    // Colour-stop alpha is NOT in this pair: the glow does not see it. The mean is
    // too wide near the line, so addPieceGlowFix corrects it per piece.
    vec2 gatheredCover = vec2(emitCoverGathered, segCoverGathered);

    // --- Analytic halo + bloom --------------------------------------------
    // Closed forms summed OVER THE EMITTER'S PIECES: four straights between the
    // tangent points and, above cornerRadius 0, four corner arcs developed onto
    // their tangents. One infinite-line term at the nearest distance creases along
    // the medial axis instead. See
    // docs/design/corner-crease-and-filament-nyquist.md.
    //
    // Per edge, the perpendicular distance is the per-axis offset, and the segment
    // runs the opposite axis's extent, TRIMMED TO THE TANGENT POINTS.
    vec2  straight = max(halfSize - vec2(uCornerRadius), vec2(0.0));
    float aLeft  = abs(vPos.x + halfSize.x);
    float aRight = abs(vPos.x - halfSize.x);
    float aTop   = abs(vPos.y + halfSize.y);
    float aBot   = abs(vPos.y - halfSize.y);
    float tv1    = -straight.y - vPos.y;
    float tv2    =  straight.y - vPos.y;
    float th1    = -straight.x - vPos.x;
    float th2    =  straight.x - vPos.x;

    // Where the emission has to be gone: the CPU's uncapped quad-sizing formula
    // (NeonInputs::SetupGeometry), so the pedestals do not move with the outside
    // cutoff. The `sigma * reachSigmas` floor keeps it above 0 at glowRadius 0.
    float reach = max(uGlowRadius * GLOW_REACH_RADIUS_FACTOR *
                      (1.0 + uBloomStrength * uIntensity),
                      sigma * reachSigmas);

    // Each piece's own halo and bloom, and the correction to the coverage that
    // scales them (addPieceGlowFix). aTop measures to y = -halfSize.y and aBot to
    // +halfSize.y.

    // One arc over the whole ring and no segments: every piece's coverage equals
    // the gathered mean, so there is nothing to correct. It zeroes the weights
    // below, so every piece takes the correction's first return.
    //
    // Do NOT turn this into an `if (!uniformCover)` around the corrections:
    // measured on an M2 Pro, that made every scene slower at scale 1.0, fully lit
    // ones included. Notes: docs/design/neon-frag-notes.md, "uniformCover".
    //
    // Decided ONCE, on the CPU, by the test that skips baking the coverage table,
    // so wherever the table may be stale nothing reads it.
    bool uniformCover = uUniformCover != 0;

    // Each piece's linear weight in the output, for the GLOW_PIECE_MIN tests.
    // bloomGain is the renormalisation applied further down.
    float bloomPeak = BLOOM_NORM_FACTOR * PI;
    float bloomPed  = BLOOM_NORM_FACTOR * PI * bw / sqrt(reach * reach + bw * bw);
    float bloomGain = bloomPeak / max(bloomPeak - bloomPed, 1e-6);
    float haloW     = uniformCover ? 0.0 : HALO_NORM_FACTOR * HALO_GAIN;
    float bloomW    = uniformCover ? 0.0 : BLOOM_NORM_FACTOR * bloomGain * uBloomStrength;

    float hLeft  = haloSegment(aLeft,  tv1, tv2, kh);
    float hRight = haloSegment(aRight, tv1, tv2, kh);
    float hTop   = haloSegment(aTop,   th1, th2, kh);
    float hBot   = haloSegment(aBot,   th1, th2, kh);
    float pedV   = bloomSegment(reach, tv1, tv2, bw);
    float pedH   = bloomSegment(reach, th1, th2, bw);

    // The bloom's END FADE. The pedestal lands each piece's bloom on 0 at `reach`
    // with its slope still on, a crease the tone map steepens; so it is faded by
    // the piece's OWN distance, on both sides, from BLOOM_FADE_START_FRAC of
    // `reach`. Its start is floored at the cutoff's end on the fragment's side of
    // the piece, so a cutoff band is not dimmed ahead of its mask.
    //
    // Keep it a factor of the fragment's position alone and at most 1: the coverage
    // table's ratios, the field's factorisation and the CPU's bounds on the bloom
    // all rest on that.
    float bloomFadeFloor = reach * BLOOM_FADE_START_FRAC;
    float inCutEdge      = inMid + inHalf + cutGuard;
    float outCutEdge     = outMid + outHalf + cutGuard;
    vec3  bloomFade = vec3((inCutEdge  < reach) ? max(bloomFadeFloor, inCutEdge)  : bloomFadeFloor,
                           (outCutEdge < reach) ? max(bloomFadeFloor, outCutEdge) : bloomFadeFloor,
                           reach);
    // Each straight's fade starts from the cutoff on its side of that line.
    float bLeft  = bloomSegmentPedestalled(aLeft,  tv1, tv2, bw, reach, pedV,
                                           (vPos.x > -halfSize.x) ? bloomFade.x : bloomFade.y);
    float bRight = bloomSegmentPedestalled(aRight, tv1, tv2, bw, reach, pedV,
                                           (vPos.x <  halfSize.x) ? bloomFade.x : bloomFade.y);
    float bTop   = bloomSegmentPedestalled(aTop,   th1, th2, bw, reach, pedH,
                                           (vPos.y > -halfSize.y) ? bloomFade.x : bloomFade.y);
    float bBot   = bloomSegmentPedestalled(aBot,   th1, th2, bw, reach, pedH,
                                           (vPos.y <  halfSize.y) ? bloomFade.x : bloomFade.y);

    // The plain sums, and the per-piece correction to them.
    float halo  = hLeft + hRight + hTop + hBot;
    float bloom = bLeft + bRight + bTop + bBot;
    float gatheredSeg = segmentGlow(gatheredCover);
    vec4  glowFix = vec4(0.0);
    // Each straight's table is read at the fragment's projection along it from its
    // t1 end - unclamped, since past an end its coverage still changes.
    float ws       = 2.0 * straight.x;
    float hs       = 2.0 * straight.y;
    float alongX   = vPos.x + straight.x;
    float alongY   = vPos.y + straight.y;
    addStraightGlowFix(glowFix, GLOW_COVER_BAND_NEG_X, alongY, hs, aLeft, kh, gatheredCover,
                       gatheredSeg, hLeft, bLeft, haloW * hLeft, bloomW * bLeft);
    addStraightGlowFix(glowFix, GLOW_COVER_BAND_POS_X, alongY, hs, aRight, kh, gatheredCover,
                       gatheredSeg, hRight, bRight, haloW * hRight, bloomW * bRight);
    addStraightGlowFix(glowFix, GLOW_COVER_BAND_NEG_Y, alongX, ws, aTop, kh, gatheredCover,
                       gatheredSeg, hTop, bTop, haloW * hTop, bloomW * bTop);
    addStraightGlowFix(glowFix, GLOW_COVER_BAND_POS_Y, alongX, ws, aBot, kh, gatheredCover,
                       gatheredSeg, hBot, bBot, haloW * hBot, bloomW * bBot);

    // The four corner arcs. Gated because at cornerRadius 0 the four straights
    // already run corner to corner; a uniform, so uniform control flow.
    //
    // A fragment's offset from each arc centre, in that corner's own outward frame,
    // is (+/-|vPos.x| - straight.x, +/-|vPos.y| - straight.y): folding through
    // abs() puts every corner in the first-quadrant form arcTangentSegment expects,
    // the sign pair selecting which corner.
    if (uCornerRadius > 0.0)
    {
        vec2 wNear = abs(vPos) - straight;
        vec2 wFar  = -abs(vPos) - straight;

        // Which corner each arc is, for its coverage table: N is the fragment's own
        // side of an axis, F the opposite one.
        vec2 sN    = vec2(vPos.x >= 0.0 ? 1.0 : -1.0, vPos.y >= 0.0 ? 1.0 : -1.0);

        // One shared pedestal for all four arcs. An arc's developed extent at a
        // given distance does not depend on where the fragment sits, so evaluated
        // CENTRED it is an expression in uniforms alone; lam is pinned to its value
        // at `reach`. The straights cannot share one: their half-length routinely
        // exceeds `reach`.
        //
        // Do NOT collapse this further to bw*L/c^2 (atan(x) -> x): the few percent
        // that over-subtracts dims a circle by far more, through the clamp. Notes:
        // docs/design/neon-frag-notes.md, "The arcs' shared pedestal".
        float arcC        = sqrt(reach * reach + bw * bw);
        float arcLamPed   = sqrt((reach + uCornerRadius) * uCornerRadius);
        float arcPedestal = uCornerRadius / arcLamPed *
                            bw / arcC * 2.0 * atan(arcLamPed * HALF_PI / (2.0 * arcC));

        // Each arc in turn. Keep the order of the two sums: a fully lit ring's bits
        // depend on it.
        vec2 cornerGlow = vec2(0.0);
        addCornerPiece(cornerGlow, glowFix, vec2( sN.x,  sN.y), vec2(wNear.x, wNear.y), kh, bw, arcPedestal,
                       bloomFade, gatheredCover, gatheredSeg, haloW, bloomW);
        addCornerPiece(cornerGlow, glowFix, vec2( sN.x, -sN.y), vec2(wNear.x, wFar.y),  kh, bw, arcPedestal,
                       bloomFade, gatheredCover, gatheredSeg, haloW, bloomW);
        addCornerPiece(cornerGlow, glowFix, vec2(-sN.x,  sN.y), vec2(wFar.x,  wNear.y), kh, bw, arcPedestal,
                       bloomFade, gatheredCover, gatheredSeg, haloW, bloomW);
        addCornerPiece(cornerGlow, glowFix, vec2(-sN.x, -sN.y), vec2(wFar.x,  wFar.y),  kh, bw, arcPedestal,
                       bloomFade, gatheredCover, gatheredSeg, haloW, bloomW);
        halo  += cornerGlow.x;
        bloom += cornerGlow.y;
    }

    halo    *= HALO_NORM_FACTOR;
    bloom   *= BLOOM_NORM_FACTOR;
    glowFix *= vec4(HALO_NORM_FACTOR, HALO_NORM_FACTOR, BLOOM_NORM_FACTOR, BLOOM_NORM_FACTOR);

    // The RENORMALISATION: the pedestalled sum scaled back up by peak / (peak -
    // pedestal), so the value on the line keeps BLOOM_NORM_FACTOR's calibration.
    // The halo needs no pedestal: at `reach` it is ~2e-4 of peak.
    bloom      = bloom * bloomGain;
    glowFix.zw = glowFix.zw * bloomGain;

    // glowRadius 0 must read as "filament only", but the profile at radius 0 is a
    // sub-pixel spike of FULL height, so both layers fade in over glowRadius = [0,
    // GLOW_GATE_FADE_PX]. A fixed px width, so brightness does not follow the
    // rect's size; full-res, so converted.
    float glowGate = clamp(uGlowRadius / (GLOW_GATE_FADE_PX * uResolutionScale), 0.0, 1.0);

    // Compose: base arc x intensity + segments, which do not read the intensity.
    // EACH SOURCE CARRIES ITS OWN COVERAGE: one shared gate let a segment's lift
    // the arc's term where no arc covers.
    vec3 arcCol = col * uIntensity;

    // THE TWO TAKE DIFFERENT COVERAGES, and that is the point. The filament lives
    // ON the perimeter, so it takes the POINTWISE pair. The halo and bloom are
    // integrals over the whole emitter, so they take the GATHERED pair plus
    // glowFix, the per-piece correction.
    vec3 emitFil  = arcCol * filament.x          + segColHue  * filament.y;
    vec3 emitGlow = arcCol * gatheredCover.x     + segColHue  * gatheredSeg;

    vec3 result  = emitFil  * filamentCoreAt * FILAMENT_GAIN  * lineGate;
    result      += (emitGlow * halo  + arcCol * glowFix.x + segColHue * glowFix.y) * HALO_GAIN      * glowGate;
    result      += (emitGlow * bloom + arcCol * glowFix.z + segColHue * glowFix.w) * uBloomStrength * glowGate;

    // NEITHER the one-sided cut NOR the cutoff masks belong here: both are
    // COVERAGE, applied below the grade. The quad-edge fade below is the one mask
    // that shapes emission: it hides a clip rather than drawing an edge.

    // --- Quad-edge fade ----------------------------------------------------
    // The draw quad ends uQuadMargin past the rect ON EACH AXIS, and the emission
    // fades to zero before it. PER-AXIS (dQuad), not from d: what this hides is a
    // rectangle.
    //
    // fadeStart is floored at the outside cutoff's end when that falls inside the
    // quad, so the ramp never dims the band's outer edge before the cutoff's mask
    // does. Either way fadeStart < uQuadMargin (an inverted smoothstep is
    // undefined).
    float fadeFloor = uQuadMargin * QUAD_FADE_START_FRAC;
    // Where the band's emission ends. NeonInputs::SetupGeometry caps uQuadMargin at
    // the same end plus 1 full-res px, so while that cap holds the fade starts
    // there.
    float cutEdge   = outMid + outHalf + cutGuard;
    float fadeStart = (cutEdge < uQuadMargin) ? max(fadeFloor, cutEdge) : fadeFloor;
    float dQuad     = sdRoundBox(vPos, halfSize + vec2(uQuadMargin), 0.0);
    result *= 1.0 - smoothstep(-(uQuadMargin - fadeStart), 0.0, dQuad);

    // --- The grade is the caller's -------------------------------------
    edge = NeonEdge(d, sideBack, sideSoft, inHalf, outHalf, dIn, dOut);
    return result;
}
